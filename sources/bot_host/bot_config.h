// bot_config.h: bots.json, the bot host's settings (d-151), generated with defaults on first run.

#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace hb::bot_host
{

/// <summary>Where the server's bot socket is and which file holds the shared secret.</summary>
/// <tags>bots.json, server, secret</tags>
struct server_settings
{
	std::string host = "127.0.0.1";   // IPv4 literal: the server's bot port listens on 127.0.0.1 only
	int port = 9909;                  // the server's bots.port default (server.local.json)
	std::string secret_path = "bot_secret.key";   // relative to the config folder unless absolute
};

/// <summary>The bot account names: prefix plus a zero-padded number (d-148), and the pool the host draws from.</summary>
/// <tags>bots.json, accounts</tags>
struct account_settings
{
	std::string prefix = "bot-";
	int digits = 6;
	int start = 1;
	int pool_size = 300;
};

/// <summary>The sine-wave population (d-149): online count between min and max over period_minutes.</summary>
/// <tags>bots.json, population, sine wave</tags>
struct population_settings
{
	int min = 20;
	int max = 200;
	double period_minutes = 1440.0;
	double phase_minutes = 0.0;
	double jitter = 0.1;                   // a fraction of the amplitude, drawn afresh once a minute
	int logins_per_minute = 10;            // also spaces the logins evenly (the staggered start)
	int login_batch_size = 0;              // 0: off (logins_per_minute rules); else this many logins per batch (0..1000, HH-0717)
	double login_batch_minutes = 5.0;      // minutes from one batch's first login to the next batch's (0.05..1440)
	double login_batch_spacing_seconds = 3.0;   // between the logins inside a batch (0..600)
	int relogin_cooldown_seconds = 60;     // a bot that logged out waits this long before it may log in again
	int drain_minutes = 15;                // at shutdown, how long the bots get to leave through a building before they log out where they stand
	int max_catch_up_ticks = 2;            // ticks the host's loop may run late and still catch up; past it the deadline restarts (0..50,
	                                       // HH-0721)
	int failure_cooldown_ms = 30000;       // after a failed session, times the failures in a row (0..3600000, HH-0758)
	int max_cooldown_steps = 10;           // the failures in a row that still lengthen that wait (1..1000)
	int task_retry_ms = 5000;              // after a failed task, times the failures in a row (0..600000)
	int task_retry_max_ms = 60000;         // the longest wait after a failed task (0..3600000)
	int max_task_failures = 5;             // failed tasks in a row before the bot is sent home (1..1000)
};

/// <summary>One weighted behaviour type, with the maps and level range it plays in.</summary>
/// <tags>bots.json, behaviours</tags>
struct behaviour_settings
{
	std::string name;
	int weight = 0;
	std::vector<std::string> maps;
	int level_min = 1;
	int level_max = 180;
};

/// <summary>How a leaving bot logs out (d-149): inside one of its home town's buildings, untouched for idle_seconds.</summary>
/// <tags>bots.json, logout</tags>
struct logout_settings
{
	std::map<std::string, std::vector<std::string>> town_buildings;   // town map -> the building maps a bot of that town logs out in (barracks never)
	int idle_seconds = 12;               // never below 11 (the client's logout count)
	int task_timeout_seconds = 600;      // the whole walk to a building; past it the bot logs out where it stands
	int max_building_failures = 3;       // buildings tried before the bot logs out where it stands (a report candidate)
};

/// <summary>The wander task (the placeholder behaviour until HH-0655): random walks in the home town.</summary>
/// <tags>bots.json, wander, behaviour</tags>
struct wander_settings
{
	int min_minutes = 1;
	int max_minutes = 5;
	int leg_min_tiles = 6;       // also how far off its way a wrong turn (HH-0688, a low-intelligence detour) takes a bot,
	int leg_max_tiles = 25;      // a short leg keeps a leaving bot's wait short; also: only a walk longer than this takes a wrong turn
	int pause_min_seconds = 2;
	int pause_max_seconds = 8;
	double long_pause_chance = 0.15;     // a pause that runs long instead, as a player reading chat or the map
	int long_pause_max_seconds = 45;
	double stop_chance = 0.25;           // a leg that stops part way for a moment, then carries on
	int building_weight = 4;             // where a leg goes: near a listed building's entrance,
	int player_weight = 2;               // near another player in view,
	int random_weight = 4;               // or a random reachable tile
	// The shape of a wrong turn (HH-0688, a low-intelligence detour: geometry, not an intelligence knob); each key range-checked
	int detour_min_degrees = 45;         // it leaves its way at an angle from this (0..180) ...
	int detour_max_degrees = 135;        // ... to this (0..180, not below the minimum), drawn per wrong turn
	double detour_left_chance = 0.5;     // to the left with this chance, else to the right (0..1)
	int detour_tries = 8;                // waypoints drawn before the wrong turn is given up (1..100)
	// HH-0754, the wrong turn's size (d-167): a slip strays wrong_turn_slip_mild (a bright bot) up to wrong_turn_slip_gross (a new player)
	// times leg_max_tiles (wits::grow)
	double wrong_turn_slip_mild = 1.0;   // (0..5)
	double wrong_turn_slip_gross = 2.0;  // (0..5)
};

/// <summary>Joining a town (HH-0655 will request it): never below min_level (2.20 Game.cpp RequestCivilRightHandler: level 5).</summary>
/// <tags>bots.json, citizenship</tags>
/// <remarks>The bot host makes no citizenship request yet: every bot is a traveller with a home town derived from its number.</remarks>
struct citizenship_settings
{
	int min_level = 5;
};

/// <summary>Where the server's world files are, read-only (HH-0653): the .amd tile maps and world.db.</summary>
/// <tags>bots.json, world, map data</tags>
struct world_settings
{
	std::string mapdata_dir = "../mapdata";    // relative to the config folder unless absolute (game/server/bots -> game/server/mapdata)
	std::string world_db = "../db/world.db";
	std::string formulas_dir = "../formulas";  // the server's formula files: the level exp table and the HP/MP/SP maxima (HH-0663)
};

/// <summary>A personality trait's range: each bot draws its value once, from its account number and brain.seed.</summary>
/// <tags>bots.json, brain, personality</tags>
struct trait_range
{
	double min = 0.0;
	double max = 1.0;
};

/// <summary>The personality ranges (HH-0655 plan section 4); every bot's traits fall inside them.</summary>
/// <tags>bots.json, brain, personality</tags>
struct personality_ranges
{
	trait_range caution{0.2, 0.8};          // how early it drinks, flees and avoids danger
	trait_range sociability{0.1, 0.9};      // parties and idles near others
	trait_range chattiness{0.0, 0.6};       // how often it says something
	trait_range greed{0.2, 0.8};            // how much loot it carries before selling
	trait_range curiosity{0.1, 0.6};        // how often it tries a hunting spot it knows little about
	trait_range session_minutes{30.0, 180.0};   // how long it likes to play in one sitting
	trait_range pause_scale{0.7, 1.5};      // stretches every pause it makes
	trait_range intelligence{0.3, 0.9};     // HH-0688 (d-182): 1 plays perfectly, lower makes mistakes, 0 plays like a new player; within
	                                        // 0..1. The default deals no perfect bot and no hopeless one: at 0.9 a mistake is rare (about 1
	                                        // decision in 300 with the default curve), at 0.3 about 1 in 6
	trait_range aggression{0.05, 0.95};     // HH-0672 (d-168): how readily it picks a fight with a player (bot_pvp.h); within 0..1
	double road_stamina_potions = 0.3;      // HH-0718 (d-190): the share of bots that drink a revitalizing potion on a long road when their SP
	                                        // runs low (travel.road_potion_*) and carry a few extra (errands.road_potion_extra); within 0..1
};

/// <summary>The one curve every deliberate mistake follows (HH-0688, d-182: a single intelligence slider, never one per aspect): the
/// chance of a mistake at a decision is peak_mistake_chance x (1 - intelligence) ^ curve_exponent, so 0 at intelligence 1; how big a
/// mistake made is, (1 - intelligence) ^ size_exponent, from 0 (the mildest slip) at 1 to 1 (a new player's gross one) at 0.</summary>
/// <tags>bots.json, brain, intelligence, mistakes</tags>
/// <remarks>Each key has its range; a value outside it fails the load. Every behaviour rolls this same chance and grows its mistakes by
/// this same size (bot_intelligence.h): a deeper pick from its ranking, a longer lapse, more things forgotten or misspent.</remarks>
struct intelligence_settings
{
	double peak_mistake_chance = 0.35;   // the chance at intelligence 0, a new player: about one decision in three goes wrong (0..1)
	double curve_exponent = 2.0;         // above 1 keeps the clever bots nearly clean while the weak ones err often (0.1..10)
	double size_exponent = 1.5;          // a mistake's size: above 1 keeps the clever bots' slips mild (0.9: size 0.03, 0.3: 0.59, 0: 1)
	                                     // (0.1..10)
};

/// <summary>The brain (HH-0655): the seed its personalities come from, the build weights, the trait ranges, where each bot's knowledge
/// file lives and whether each decision is logged.</summary>
/// <tags>bots.json, brain</tags>
/// <remarks>An account keeps its personality from run to run while seed stays the same; change seed to deal every bot a new one
/// (a build once chosen is kept in the bot's knowledge file: stats cannot be reset).</remarks>
struct brain_settings
{
	int seed = 1;
	int warrior_weight = 60;                // builds.warrior
	int mage_weight = 40;                   // builds.mage
	personality_ranges personality;
	intelligence_settings intelligence;     // brain.intelligence: the mistake curve
	std::string knowledge_dir = "brains";   // relative to the config folder unless absolute
	bool decision_log = true;               // one line per decision on the brain log
};

/// <summary>What a bot picks up from a kill (HH-0734, d-167): the bar for loot it would sell, the bag room it keeps, how light a load may
/// carry anything a shop buys, the gear it wears when it beats its own, the quest items it banks, and how long it remembers a drop it
/// left. Written under errands.loot in bots.json: the errand that sells and banks the loot reads the same keys. Each key has its range.</summary>
/// <tags>bots.json, loot, judge item</tags>
/// <remarks>light_load_share must stay below errands.bag_full_weight_share, or loot could fill the bag to a trip it never sends.</remarks>
struct loot_settings
{
	double sell_bar_per_stone = 20.0;      // gold a stone loot must sell for, times (1 - greed), once the load is past light_load_share
	int reserve_base = 8;                  // free bag slots kept for what matters: base less round(greed x reserve_span) ...
	int reserve_span = 6;                  // ... so a greedy bot keeps base - span
	double light_load_share = 0.5;         // up to this share of the carry weight after the pickup, anything that sells for min_sale_gold is kept
	int min_sale_gold = 5;                 // what the shop pays (half the price) for a light-load pickup at least
	bool equip_upgrades = true;            // a weapon or armour piece that beats what it wears is kept and put on
	double weapon_margin = 1.2;            // a weapon's damage a second must beat the wielded one's by this factor
	double armour_margin = 1.2;            // an armour piece's defence must beat the worn piece's by this factor (a bare place takes any)
	double upgrade_min_skill_share = 0.5;  // a weapon replaces the wielded one only when its skill is at least this share of the wielded one's
	int special_max_carried = 8;           // quest items it holds at most, all kinds together (they are banked at the next errand)
	// Attribute weights (HH-0764): an item with a prefix or secondary attribute is worth (1 + the sum of weight x the attribute's real
	// effect) times what its base is worth, in the same comparison as the margins above. The effect is value x the server's multiplier
	// (attribute_*_types): a percentage, a point of damage or a point of ratio, as the key says. Melee-only attributes count 0 for a caster, and mana converting 0 for anyone else.
	// Sharp and Ancient add flat damage, so they count as the share of the weapon's own average damage they add (HH-0770).
	double exp_bonus_weight = 0.03;            // per percent of experience (ExperienceBonus: value 1 or 2 x 10 = +10% or +20%)
	double gold_bonus_weight = 0.004;          // per percent of gold dropped (GoldBonus: 5 x 10 = +50%)
	double hit_prob_weight = 0.004;            // per point of attack ratio (HittingProb: value x 7)
	double defense_ratio_weight = 0.004;       // per point of defence ratio (DefenseRatio: value x 7)
	double poison_resistance_weight = 0.002;   // per point of poison resistance (value x 7)
	double magic_resistance_weight = 0.004;    // per point of magic resistance (value x 7)
	double physical_absorb_weight = 0.006;     // per percent of physical damage absorbed (value x 3)
	double magic_absorb_weight = 0.006;        // per percent of magic damage absorbed (value x 3)
	double hp_recovery_weight = 0.002;         // per point of HP recovery (value x 7)
	double sp_recovery_weight = 0.001;         // per point of SP recovery (value x 7)
	double mp_recovery_weight = 0.002;         // per point of MP recovery (value x 7)
	double combo_damage_weight = 0.03;         // per point of consecutive-attack damage (ConsecutiveAttack: value x 1)
	double sharp_weight = 1.0;                 // times the share of the weapon's own average damage it adds (Sharp prefix: value x 1 flat, item_manager.cpp; 1 is exact)
	double ancient_weight = 1.0;               // the same for the Ancient prefix (value x 1 flat; it also hardens the weapon)
	double special_weight = 1.0;               // cast gear only (HH-0770): casting worth per percent of cast chance (Special prefix: value x 3, magic_manager.cpp),
	                                           // in the units of the wand's own worth, 1 + its mana save percent
	// The d-202 tier line (HH-0770): an attributed item whose items.sell_price reaches the floor is kept (worn, or banked); below it, it is
	// worn while it beats what the bot wears, else sold, never banked. Tools (no weapon skill: pick axe, hoe) never reach it
	int keep_rare_min_price = 500;             // weapons and anything not armour (great_sword 500, war_axe and flameberge 700)
	int keep_rare_armour_min_price = 1000;     // armour and shields (chain mail 1200, plate leggings 1000, full helm 1500, lagi shield 1300)
	double critical_weight = 0.02;             // per point of Critical prefix (value x 1)
	double poisoning_weight = 0.004;           // per point of Poisoning prefix (value x 5)
	double agile_weight = 0.1;                 // for the Agile prefix (a swing a tick faster; it has no value)
	double strong_weight = 0.0005;             // per percent of durability (Strong prefix: value x 7)
	double light_weight = 0.0005;              // per percent of weight cut (Light prefix: value x 4)
	double mana_converting_weight = 0.02;      // per point of mana converting (ManaConverting prefix, casters only: value x 1; 13 is the server's cap on the sum, the seed's max per item is 6)
	double crit_chance_weight = 0.02;          // per point of critical chance (CritChance prefix: value x 1, capped at 20 by the server)
	int left_memory_seconds = 120;         // a drop it left is not judged (nor logged) again this long; 0 forgets at once
	// Free gold (HH-0768): gold on top of a tile in view that is not its own kill's, taken while it roams or pauses at a hunt
	int free_gold_detour_tiles = 8;        // taken only this many tiles off or fewer (0: never takes free gold)
	int free_gold_player_radius = 5;       // free when no other active player (hunt.contest_active_ms) stands this near it ...
	int free_gold_grace_seconds = 60;      // ... or once the bot has seen it lie this long (the courtesy for a player still fighting or looting there)
	int free_gold_retry_seconds = 600;     // free gold it could not reach or the server refused is not tried again this long (30..3600)
	std::vector<std::string> special_items{"an_ancient_piece_of_stone_ul", "an_ancient_piece_of_stone_ll", "an_ancient_piece_of_stone_ur",
		"an_ancient_piece_of_stone_lr", "ancient_tablet"};   // items rows (unique_name) kept whatever they sell for, and banked rather than sold
};

/// <summary>Town errands (HH-0667, d-167: every part of a bot's behaviour is tunable): when a bot goes to town, what it keeps, buys,
/// repairs and banks, and how it paces itself there. Each key has its range; a value outside it fails the load with one line per bad key.</summary>
/// <tags>bots.json, errands, shops, bank</tags>
/// <remarks>Server limits stay in code (12 sell entries, 1..50 a purchase, the client's 8-tile deposit reach). Shares are of the
/// maximum (slots, weight, durability); scores are 0..1 against min_score.</remarks>
struct errand_settings
{
	// When to go (bot_errands.h errand_due)
	int bag_full_free_slots = 5;           // this few free bag slots or fewer: the bag is full (urgent)
	double bag_full_weight_share = 0.9;    // or this share of the carry weight
	int bag_nearly_full_free_slots = 10;   // nearly full (not urgent)
	int min_sellable_full = 3;             // a full bag sends it to town only when this many slots can be sold or banked
	int min_sellable_nearly_full = 5;
	double repair_below_share = 0.3;       // the wielded weapon's durability below this share: a blacksmith visit to repair it (HH-0731)
	double repair_opportunistic_share = 0.5;   // at the blacksmith anyway, a weapon below this share is repaired too; at least repair_below_share
	double repair_urgent_share = 0.1;      // below this share the repair is urgent (the weapon is about to break); at most repair_below_share
	double score_bag_full = 1.0;
	double score_weapon_broken = 0.95;
	double score_out_of_supplies = 0.7;
	double score_weapon_worn = 0.6;
	double score_upgrade = 0.5;
	double score_nearly_full = 0.5;
	double min_score = 0.5;                // an errand below this score is not due
	int spacing_minutes = 15;              // between errands that are not urgent
	int urgent_spacing_minutes = 3;        // between urgent ones (an errand that could not empty the bag does not repeat at once)
	int failure_backoff_minutes = 10;      // no errand at all after one failed
	int supplies_spacing_minutes = 2;      // out of supplies waits only this long after the last errand (HH-0769: a supply used up after a full restock) ...
	int supplies_short_limit = 1;          // ... until this many errands in a row ended still out of supplies (a slip, too little gold): then spacing_minutes (0: always spacing_minutes)
	int urgent_check_seconds = 5;          // how often a hunt is checked for an urgent errand (it stops between fights)
	// What to carry (supply_targets_for: base + per_caution x caution, rounded)
	int health_base = 4;
	double health_per_caution = 6.0;
	int mana_base = 4;                     // mages only
	double mana_per_caution = 4.0;
	int revitalizing_base = 2;             // the poison cure (HH-0727: sized for scorpions and such, which poison)
	double revitalizing_per_caution = 2.0;
	int road_potion_extra = 3;             // a bot with the road_stamina_potions trait carries this many more (HH-0718, d-190)
	int food_base = 2;
	double food_per_caution = 2.0;
	int restock_health_below = 2;          // fewer health potions than this: out of supplies, an errand restocks (1: only at none; HH-0727)
	int restock_cure_below = 1;            // fewer revitalizing potions (the poison cure) than this: out of supplies (0: never for a cure)
	int heal_shop_max_doors = 3;           // hurt with no health potion and a shop this many doors away or fewer: it goes to buy one and
	                                       // heals there rather than waiting to regenerate; further, it rests (HH-0727, d-192)
	double recall_min_caution = 0.3;       // a bot this cautious or more carries recall scrolls
	int recall_min_level = 10;             // so does a bot of this level or higher, however bold (HH-0737; 2.20 players carry one); a recall
	                                       // scroll it lacks counts as out of supplies
	int recall_count = 1;
	// HH-0711: scrolls by the danger of where it hunts, however bold (hunt_recall_danger, supply_targets_for)
	double recall_danger_min = 0.2;        // a hunt this dangerous or more (0..1: casters and archers, kinds too strong for it, deaths and hazards) carries scrolls
	int recall_danger_base = 1;            // ... at least this many
	double recall_per_danger = 2.0;        // ... plus this x the danger, rounded
	double recall_per_caution = 1.0;       // ... plus this x its caution, rounded (personality varies the count)
	int recall_level_step = 25;            // ... plus one a this many levels (a deeper character has more to lose)
	int recall_danger_max = 5;             // ... never more than this
	double recall_gold_share = 0.25;       // the scrolls it BUYS for danger, past the caution and level count, cost at most this share of its gold (carried and banked); scrolls it holds are kept up to the uncapped target (0: none bought for danger)
	int recall_ranged_range = 3;           // a monster that shoots from this many tiles or more counts as a caster for the hunt's danger
	double score_no_potions = 0.9;         // no health potion at all and gold for one: an urgent errand, over a worn or upgrade run (HH-0737)
	double keep_supplies_factor = 2.0;     // supplies past this times the target are sold
	int free_slots_after_buying = 8;       // purchases never fill the bag past this many free slots
	// Spending (greed is thrift: a greedy bot spends less and banks sooner)
	double weapon_budget_share = 0.8;      // of the gold left after supplies, less weapon_budget_greed_cut x greed
	double weapon_budget_greed_cut = 0.5;
	double armour_budget_share = 0.25;     // of the gold left after the weapon, for one cheap armour piece
	double upgrade_margin = 1.2;           // a weapon is an upgrade when its damage a second beats the current by this factor
	int pocket_gold_base = 100;            // kept on hand: base + per_level x level
	int pocket_gold_per_level = 20;
	int deposit_min_base = 100;            // a surplus past the pocket is banked from base + thrift x (1 - greed)
	int deposit_min_thrift = 400;
	int max_sell_batches = 4;              // sell lists at one stop (12 items each)
	int max_bank_items = 5;                // items deposited on one errand (gold aside)
	int max_withdraw_items = 3;            // items taken back from the bank on one errand (judge_bank, HH-0770: to wear, or to sell); 0 never reads the bank
	int withdraw_free_slots = 2;           // ... only while the bag keeps this many free slots after the item (the loot is sold after the warehouse)
	// Pacing
	int browse_min_ms = 2000;              // standing at a counter before the first action
	int browse_max_ms = 6000;
	int action_min_ms = 800;               // between actions
	int action_max_ms = 3000;
	int answer_timeout_ms = 5000;          // a request with no answer this long has failed (never sent again)
	int keeper_search_tries = 3;           // walks further in when the keeper is not in view
	int keeper_wait_ms = 3000;             // looks for the keeper this long after a door or a walk in (NPCs arrive with the entity batches)
	int walk_in_min_tiles = 3;             // how far each walk further in goes
	int walk_in_max_tiles = 6;
	int approach_min_tiles = 2;            // how close it walks to a keeper
	int approach_max_tiles = 3;
	int task_timeout_minutes = 20;         // the whole errand
	// Hunger and the supplies' gold (after the HH-0667 live run: bots starved on a hunt that a non-urgent errand never stopped)
	int starving_hunger = 30;              // no food and hunger this low or lower: an urgent errand (at 0 nothing regenerates)
	double score_starving = 0.9;
	int food_hunger_target = 50;           // food bought on top of the target to bring hunger up to this (it eats them as it shops)
	int supply_keep_gold = 20;             // supplies past one of each kind never spend the last of this much gold
	// HH-0754, the restock slip's size (d-167): a slip buys this share fewer health potions, restock_slip_mild (a bright bot) to
	// restock_slip_gross (a new player)
	double restock_slip_mild = 0.0;        // (0..1)
	double restock_slip_gross = 0.5;       // (0..1)
	loot_settings loot;                    // errands.loot (HH-0734)
};

/// <summary>Magic (HH-0668, d-167): which spells a mage learns at the wizard tower and when, how it casts (distance, the pause after the
/// cast's frames, the gap between releases), when it falls back to its weapon, and when it heals and shields itself. Each key has its
/// range; a value outside it fails the load with one line per bad key.</summary>
/// <tags>bots.json, magic, spells, wizard tower</tags>
/// <remarks>Server rules stay in code (bot_magic.h): the cast's frames (action_timing.h), the 1000 ms between releases
/// (magic_manager.cpp player_magic_gate), the hands a cast needs, the cast and hit chance formulas. server_min_hit_ratio and
/// server_max_hit_ratio mirror the server's server.json combat.min_hit_ratio and max_hit_ratio: change them together.</remarks>
struct magic_settings
{
	// Learning (bot_magic.h next_spell_to_learn)
	std::vector<int> learn_order{0, 1, 12, 10, 23, 20, 13, 21, 28, 37, 30, 43, 47, 60, 74, 81, 91};   // magic_configs ids, the first learnable unknown one next
	double min_cast_chance = 0.4;          // a spell is learned and cast only when the server's cast chance for it reaches this share
	int learn_gold_reserve = 100;          // gold kept after paying the tower
	double score_learn_spell = 0.6;        // the errand score of a spell to learn (never urgent)
	int study_backoff_minutes = 30;        // after the tower refuses (or does not answer) a purchase, no other spell this long
	// Casting (bot_tasks_hunt.cpp, spell_caster)
	int cast_distance_min = 2;             // a caster casts from this many tiles from its target ...
	int cast_distance_max = 6;             // ... to this many (drawn per target); at most 8, the cast range's rows down (cast_range.h)
	int release_jitter_min_ms = 60;        // after the cast's frames, before the release (a player's click)
	int release_jitter_max_ms = 300;
	int release_gap_ms = 1100;             // from the last release or swing to the next release; at least 1100 (the server's 1000 and a margin)
	int dry_cast_hits = 7;                 // a target is left after the casts that should have landed this many hits with no damage entry
	                                       // (ceil(dry_cast_hits / (cast chance x hit chance)) casts: fizzles and resists are expected)
	int kite_slack_tiles = 1;              // a step back looks this far past kite_tiles
	int max_failed_casts = 6;              // releases in a row refused (no MP fall, no fizzle) before it fights with its weapon a while
	int cast_backoff_seconds = 60;         // that while
	int kite_after_interrupts = 2;         // casts cut off by hits in a row before it steps back from what hits it (0: never)
	int kite_tiles = 3;                    // how far it steps back
	// Interrupts (HH-0739): a hit during the precast cuts the cast off, so a precast waits for a clear field
	int interrupt_window_casts = 8;        // the last this many answered casts give the interrupt share
	double interrupt_prior_share = 0.2;    // the share assumed before it has casts of its own ...
	int interrupt_prior_casts = 4;         // ... counted as this many casts
	double interrupt_back_off_share = 0.3; // at or above this share it keeps interrupt_back_off_tiles more tiles from monsters
	int interrupt_back_off_tiles = 2;
	double closing_tiles_per_second = 1.5; // how fast a monster closing in covers tiles (a precast waits when one would arrive within it): a
	                                       // typical speed (pit monsters 0.9-1.5); the pit's gap uses the worst case, pit_closing_tiles_per_second
	int precast_step_back_max = 4;         // steps back in a row for a clear precast before it casts anyway (a monster it cannot outrun)
	int cut_off_interrupts = 2;            // HH-0763: with those steps back spent, casts cut off in a row before it stops casting at the target:
	                                       // its weapon if that outpaces the monster's regen (hunt.min_damage_over_regen), else it leaves it (0..20; 0 never).
	                                       // Its own run: the kite's step back (kite_after_interrupts) does not reset it
	int cut_off_weapon_seconds = 20;       // how long it then fights with its weapon before it casts again (1..300)
	int no_attack_exit_tiles = 8;          // a no-attack tile is left for one this many steps off at most (attack spells are dropped there)
	int no_attack_exit_max = 2;            // walks off a no-attack tile on one target before it is given up
	double min_landed_share = 0.3;         // the kill-time estimate never counts fewer than this share of casts as uninterrupted
	bool area_spells = true;               // area spells (energy bolt, fire ball) while no player, non-prey or contested monster stands in reach of the area and the splashed pack stays under pack.disengage_min_threat_share
	int area_clearance_tiles = 1;          // tiles past the area that must be clear too
	double area_min_gain = 1.3;            // an area spell over a group wins when its damage over every monster in its square beats the best single-target spell's by this factor ...
	int area_min_targets = 3;              // ... or when this many monsters (the target included) stand in the square
	int area_cast_distance_min = 3;        // an area spell is cast from at least this many tiles from the aim (and past its reach); closer, it steps back, else aims off
	double resume_casting_mp_share = 0.35; // a mage fighting with its weapon puts it away and casts again from this share of its MP
	int melee_below_casts = 1;             // it takes its weapon out when its MP holds fewer casts of its cheapest attack spell (no mana potion)
	// The hands (HH-0687, bot_magic.h caster_hands): empty or a cast-allowing wand; a melee weapon only in a fight out of mana
	bool wait_for_mana = true;             // out of mana with no mana potion, it waits for its MP between fights rather than pull with a weapon
	int mana_wait_max_seconds = 30;        // after waiting this long it hunts with its weapon anyway (0: never waits)
	int loadout_check_ms = 3000;           // how often its hands are set outside a fight (a melee weapon put away, its wand taken out)
	int melee_linger_seconds = 30;         // a slip (HH-0688) keeps the melee weapon in hand this long after its MP came back
	double spot_mana_cover = 0.5;          // a spot's kind counts for a caster when its full MP and mana potions pay this share of the kill
	                                       // (with no spot open by spell, its weapon ranks the spots: rank_spots)
	int server_min_hit_ratio = 15;         // server.json combat.min_hit_ratio
	int server_max_hit_ratio = 99;         // server.json combat.max_hit_ratio
	int precast_answer_ms = 5000;          // a precast with no MotionConfirm (nor reject) this long is given up
	int cast_answer_ms = 1500;             // a release whose MP has not fallen this long fizzled or was refused (unpaid)
	int hands_answer_ms = 2000;            // a weapon or shield released for casting with no ItemReleased this long was not worn there
	// The cast trace (HH-0763 item B, bot_magic.h cast_tracker): each attack cast's outcome after its release, one feed thought per cast that did nothing
	bool trace_casts = true;               // trace casts at all
	int trace_window_ms = 1500;            // after a release, damage seen on the target (or in an area spell's square) counts as that cast's (300..20000); the next release closes it sooner
	int trace_move_ms = 400;               // a target seen off its tile this soon after the release counts as having left the aim (50..5000)
	int trace_tracked_casts = 4;           // casts followed at once, per bot (1..8)
	int trace_summary_casts = 20;          // a summary line (landed against no effect, by cause) every this many traced casts (2..1000)
	// Heal, shield and recall
	double heal_below_hp_share = 0.6;      // out of a fight (a rest, a pause between fights), a heal spell below this share of its HP
	int heal_mp_reserve_casts = 2;         // MP left after a heal for this many casts of its cheapest attack spell
	double stamina_cast_sp_share = 0.2;    // a mage that knows Staminar Recovery casts it on itself below this share of its max SP (HH-0718, d-190)
	double stamina_cast_mana_floor = 0.3;  // ... when nothing threatens it and the cast leaves at least this share of its max MP for fighting
	int stamina_retry_seconds = 2;         // after a stamina cast given up or cut off, none sooner (0..600); a refused or unpaid one waits cast_backoff_seconds
	// The defence shield (a citizen only: the server takes a traveller's mana and puts up no shield), cast by threat (HH-0748 step 4)
	double shield_threat_share = 0.15;     // when the best hits of the monsters that can hit it sum to this share of its max HP ...
	int shield_min_fight_seconds = 8;      // ... in a fight expected to last this long (a short one is not worth the mana)
	int shield_retry_max = 2;              // shield casts on one target that no mana fall confirmed (refused, fizzled, cut off) before it stops trying on it (0: never shields)
	int protect_mp_reserve_casts = 3;      // MP left after a shield for this many casts of its cheapest attack spell
	bool recall_spell = true;              // an escape with no recall scroll casts the recall spell when it knows it
	int recall_jitter_max_ms = 1500;       // past the server's recall lock, a recall (scroll or spell) waits up to this much more (a human's moment)
	// The planner (bot_magic.h spell_target_factor)
	double mana_weight = 1.0;              // how much a target that needs more MP than it has (with its potions) is marked down
	double thrift_below_cover = 1.5;       // two spells that kill in as many casts: the harder hitting one while its MP covers this many kills,
	                                       // else the one that costs less mana (HH-0748, bot_magic.h choose_attack_spell)
	// The pit tactic (HH-0748 step 5, d-195, bot_pit.h): pull a group, walk back to gather it, hold a precast and cast an area spell on the lot
	bool pit_tactic = true;                // a mage that knows an area spell pulls groups of prey
	int pit_min_group = 3;                 // (2..20) prey within pit_group_radius_tiles of one tile that make a pit
	int pit_group_radius_tiles = 4;        // (1..10) how far from the group's middle tile a monster still counts in the group
	int pit_max_pack_base = 6;             // (1..20) the most monsters a pull counts on (tags stop once this many come): base - per_caution x
	                                       // caution, never under min
	double pit_max_pack_per_caution = 3.0; // (0..20)
	int pit_max_pack_min = 2;              // (1..20)
	int pit_tag_casts = 3;                 // (0..10) casts of its cheapest spot spell a pull, each at a group monster not yet coming
	int pit_gap_tiles = 4;                 // (2..10) the nearest monster coming at least this far before it precasts; raised to what
	                                       // pit_closing_tiles_per_second needs over the cast's frames and the release jitter (pit_gap)
	double pit_closing_tiles_per_second = 1.7; // (0.1..10) a chasing monster's top speed: the server's 600 ms attack-step floor on its 300 ms NPC
	                                       // tick is 1.67 tiles a second (entity_manager.cpp, derived); typical pit monsters 0.9-1.4
	int pit_release_tiles = 2;             // (1..8) a held cast goes off once the nearest monster coming is this close, whatever the count
	int pit_hold_max_ms = 2500;            // (0..10000) a ready cast is held at most this long for more of the group to come into the square
	int pit_walk_slack_tiles = 2;          // (0..6) a walk back ends this far past the gap (and up to magic.kite_slack_tiles more)
	int pit_walk_fail_max = 2;             // (1..10) walks back in a row that cannot start before the pit ends
	int pit_min_sp = 8;                    // (0..500) a run back needs this much SP: at 0 SP the server walks a run, and a walk barely outruns
	                                       // the fastest monsters, so the pit ends instead (a walk back costs no SP and needs none)
	int pit_run_inside_tiles = 1;          // (0..10) HH-0748 step 5b: it walks back (1.79 tiles/s against the fastest monster's ~1.67, no SP) and
	                                       // runs only when a member coming at it stands more than this many tiles inside the gap (0: always runs;
	                                       // at or above the gap: never runs)
	double pit_enter_sp_share = 0.5;       // (0..1) a pit starts only with SP at this share of max SP or more (step 5b: runs drained 60-70 SP)
	int pit_idle_end_ms = 5000;            // (500..60000) no pit monster coming or attacking this long: the pit ends
	int pit_max_seconds = 120;             // (10..1800) a pit ends after this long whatever happens
	int pit_retry_seconds = 60;            // (0..3600) no new pit this long after one ended early or bailed
	// The pit's risk (HH-0748 step 6, d-197 "Riskier": enter at 60% HP with 2 potions, bail at 30%)
	double pit_enter_hp_share = 0.6;       // (0..1) a pit starts at this share of max HP or more
	int pit_enter_potions = 2;             // (0..50) ... with this many health potions or more, and never poisoned
	int pit_min_area_casts = 4;            // (0..50) ... with MP and mana potions paying this many casts of its best area spell
	double pit_kill_share = 0.5;           // (0..2) ... whose cast does this share of the kind's average HP (0: off)
	double pit_max_threat_share = 0.6;     // (0..5) ... on a group whose best hits sum under this share of max HP
	double pit_bail_hp_share = 0.3;        // (0..1) a pit bails when HP less the foreseen burst (HH-0702) falls under this share of max HP
	int pit_bail_adjacent = 3;             // (1..8) ... or this many attackers stand next to it
	int pit_bail_interrupts = 2;           // (1..20) ... or this many area casts in a row are cut off; also out of mana with no mana potion,
	                                       // poisoned, no health potion left, or hit by a monster outside the pit
	double pit_bail_floor_share = 0.2;     // (0..1) HH-0748 step 8: a late-bail slip (intelligence) lowers the bail's HP line toward this share of
	                                       // max HP and never under it (nor under pit_bail_hp_share when that is lower)
	// HH-0748 step 8, the pit slips' sizes (d-167; how often is the one intelligence slider, d-182)
	int pit_slip_stack_max = 2;            // (1..10) a fewer-stacked slip releases with up to this many fewer than area_min_targets (and at least 1)
	int pit_slip_gap_tiles_max = 2;        // (1..5) a short-gap slip leaves the gap up to this many tiles short (never under 2 tiles)
	double pit_slip_bail_mild = 0.25;      // (0..1) a late-bail slip's share of the way from pit_bail_hp_share to pit_bail_floor_share, mildest ...
	double pit_slip_bail_gross = 1.0;      // (0..1) ... and grossest (wits::grow between them by the mistake size)
	// HH-0754, the melee linger's size (d-167): a slip keeps the weapon melee_linger_seconds times melee_linger_slip_mild (a bright bot)
	// up to melee_linger_slip_gross (a new player)
	double melee_linger_slip_mild = 1.0;   // (0..10)
	double melee_linger_slip_gross = 3.0;  // (0..10)
};

/// <summary>Travel and hunting-spot choice (HH-0669, d-167): the spot catalogue, the exp-per-hour estimate it learns, danger and
/// curiosity, level bands, how deep a bot goes for its supplies, and William's paid teleport. Each key has its range; a value outside it
/// fails the load with one line per bad key.</summary>
/// <tags>bots.json, travel, hunting spot, william</tags>
/// <remarks>The server's random spawn mixes and William's rows are game data (bot_spots.h, world.db), not tunables.</remarks>
struct travel_settings
{
	// The catalogue (bot_spots.h spot_catalogue)
	std::vector<std::string> avoid_maps{"abaddon", "btfield", "maze", "procella", "inferniaa", "inferniab", "druncncity", "icebound", "godh",
		"hrampart", "toh3", "bisle", "arejail", "elvjail"};   // never hunted (endgame, event and jail maps)
	int cell_tiles = 50;                   // a random-spawn map is cut into cells this many tiles square, one spot each
	double min_cell_walkable_share = 0.25; // a cell with fewer walkable tiles is no spot
	int spot_reach_tiles = 15;             // monsters of spawn areas and of the random generator this close to a spot count in its danger
	// The estimate (bot_spots.h rank_spots): a prior from the spawn mix, blended with what the bot measured there
	double search_seconds = 20.0;          // between kills: this x sqrt(area / mobs) / 10 (a random cell's mobs: its share of the map's)
	double min_search_seconds = 3.0;       // ... clamped to min..max
	double max_search_seconds = 300.0;
	int prior_weight_seconds = 900;        // the prior counts as this much measured time
	int learn_window_seconds = 14400;      // older measurements fade past this much time at a spot
	double curiosity_weight = 1.0;         // the exploration bonus: curiosity x this x sqrt(ln(N + 1) / (n + 1))
	double door_penalty = 0.05;            // a score is divided by 1 + route cost x this (a door 1, a monster map passed 10 more)
	double current_map_bonus = 1.5;        // a player hunts where it stands before travelling
	double home_farm_bonus = 1.25;
	double last_spot_bonus = 1.25;         // hysteresis: the spot it just hunted well keeps this much more
	int stay_bonus_fade_level = 40;        // HH-0772: the three bonuses above fade from whole at level 1 to stay_bonus_floor_share at this level
	                                       // (2..1000). Measured 2026-12-08: level 40-59 bots hunted town and farm maps in 64% of plans while the
	                                       // pool rated 2ndmiddle and middleland at 2-3x their exp/h; a new bot keeps its town (level 5: 92%)
	double stay_bonus_floor_share = 0.2;   // HH-0772: the share of each bonus kept from stay_bonus_fade_level up, a little hysteresis (0..1)
	bool log_plan_ranking = true;          // HH-0772: a debug line per hunt plan with the closed spots by reason and the best spots' score parts
	                                       // (rank_breakdown); about 35 MB a day a log file at 400 bots, so off once the live measurement is done
	// Crowds (HH-0740): the players it expects about a spot now (hunt.crowd_radius_tiles of it), from its looks as they fade
	// (explore.player_half_life_seconds, HH-0792)
	int crowd_spot_players = 6;            // up to this many players about a spot are no crowd; twice as many is the full penalty (1..100)
	double crowd_penalty = 0.6;            // a full crowd divides the spot's score by 1 + this (0..3; 0 off). With the default last_spot_bonus
	                                       // (1.25) a full crowd at the spot it hunted well drops it under an equal spot (1.25 / 1.6 < 1); a
	                                       // mild one (a fifth over crowd_spot_players) does not. From stay_bonus_fade_level the
	                                       // bonus is 1.05 (stay_bonus_floor_share 0.2): a crowd costing over 5% drops the spot under an equal one
	double max_danger_share = 0.3;         // a spot is skipped when more of the monsters about it than this x (danger_caution_base - caution)
	double danger_caution_base = 1.5;      // ... are too strong for it: a bold bot (caution 0) takes 1.5 x the share, a careful one 0.5 x
	double no_potion_danger_factor = 0.3;  // with no health potion the danger-share limit is this share of itself, and a slip does not widen
	                                       // it: a bot without potions refuses spots with strong monsters (HH-0737)
	// The road (HH-0718, d-190): a bot with the road_stamina_potions trait drinks a revitalizing potion on a long walk
	double road_potion_sp_share = 0.1;     // when its SP is below this share of its max (0..1)
	int road_potion_min_tiles = 30;        // and the walk or door leg it is on has more than this many steps left (0..1000)
	int road_potion_keep = 2;              // and it holds more than this many revitalizing potions: those stay for the poison cure (0..20)
	// The prey gate (HH-0729): a monster the bot takes no new prey of, at the spot ranking and on arrival alike (score_target)
	double spot_max_hit_share = 0.3;       // its best hit is over this share of the bot's max HP (0..1; 0 off). Giant scorpion 15, helhound 35,
	                                       // troll 40: over 175 HP that is 0.09, 0.2, 0.23
	double spot_max_kill_risk = 0.6;       // killing it costs more than this share of max HP, from its damage and the bot's swings (0..1; 0 off).
	                                       // Measured: giant scorpions cost level 28 bots 15.9 HP a kill of 175 (0.09), ants 0.5-3.6. The model
	                                       // (--brain-check, a 10-damage weapon, 196 HP) gives scorpion 0.12, zombie 0.20, skeleton 0.20, ant 0.015:
	                                       // it ranks the kinds right and a weaker weapon scales every cost up. 0.6 keeps every d1 map and
	                                       // huntzone open to the sweep warrior and mage (levels 20-60); lower it to keep weak bots off them
	int spot_gate_min_level = 10;          // the two limits above hold from this level up: a new bot hunts what it can (1..200)
	double spot_strong_kind_share = 0.1;   // a spot is skipped when a kind the gate refuses is this share of the monsters about it (0..1; 0 off);
	                                       // with nowhere open the ranking drops this rule rather than leave the bot no spot (as HH-0737)
	double map_max_danger_share = 0.04;    // HH-0783: a spot is skipped when more of the living monsters on its map, or on a monster map the way
	                                       // there passes, than this x (danger_caution_base - caution) out-hit it (out_hits: over spot_max_hit_share
	                                       // of its max HP) (moved like max_danger_share for a slip; dropped before spot_strong_kind_share when
	                                       // it leaves nowhere open; 0..1; 0 off, which leaves the map_refused_kinds refusal on: that is
	                                       // turned off by map_refused_below_level 0). On 2ndmiddle the share is 0.095 for a 100-116 HP bot
	                                       // (helhound 35, troll 40, cyclops 48), 0.054 at 117-133 (troll, cyclops), 0.027 at 134-159 (cyclops)
	                                       // and 0 from 160 HP; golems (28) count only once they have killed it (map_killer_min_danger)
	bool map_caster_rule = false;          // HH-0773: the map rule also counts a caster (magic_level > 0: helhound, cyclops, rudolph) the bot
	                                       // would not fight at full HP (out_casts, by its spells for a mage): their spells come from 9 tiles
	                                       // and keep the recall lock up. Live 03:18-03:28: 11 of 13 deaths were helhounds on 2ndmiddle, which
	                                       // the melee rule reads as 0% at 150-300 HP. Off by default: on, every level 20-60 bot loses 2ndmiddle,
	                                       // dglv2, huntzone2, middled1x, middleland and its d1 map (out_casts refuses helhounds and cyclopes
	                                       // even at level 60), which leaves farms, town and middled1n; the Coordinator's call (--brain-check
	                                       // prints the trade)
	double map_killer_min_danger = 0.6;    // HH-0773: a kind whose own deaths by it weigh this much (kind_danger: weight x killer_kind_share)
	                                       // counts as out-hitting it on every map and on the maps a way passes, not only where it died (0..2;
	                                       // 0 off). A fresh death is 0.5, so it takes two recent deaths by a kind: one fluke death to an orc
	                                       // does not close every map orcs live on; two at once fall under 0.6 after about 1.5 h of play
	std::vector<std::string> map_refused_kinds{"helhound"};   // HH-0773: under map_refused_below_level a map where these kinds (npc_configs
	                                       // unique_name) are map_refused_min_share of the living monsters is shut, and so are the maps whose
	                                       // way passes it, whatever the bot's caution. Live 06:17-06:48: 9 of 12 deaths were helhounds on
	                                       // 2ndmiddle (levels 27-45), 7 of them under 40; the kill rarely comes on the spot but in the flight
	                                       // after (casters keep the recall lock up). A list, read on its own
	double map_refused_min_share = 0.03;   // the share of a map's living monsters map_refused_kinds must be to shut it (0..1; 0: any one). Live
	                                       // 08:41-09:38: 13 of 30 deaths were helhounds, on 2ndmiddle (4.1%) at caution 0.25-0.43, whose map
	                                       // limit (0.04-0.06) the old add-to-the-out-hit-share rule stayed under. Helhound shares: toh1 25%,
	                                       // aresdend1/elvined1 10.5%, dglv4 10.1%, 2ndmiddle 4.1%; middled1x and dglv3 2.0%, dglv2 1.5%,
	                                       // huntzone3/4 1.2% (--brain-check prints them). 0.03 shuts the first group and not the stray ones
	int map_refused_below_level = 60;      // the level map_refused_kinds count under (0..200; 0 off). Under 40 it closes 2ndmiddle (and for a level 39
	                                       // warrior at caution 0.25 its d1 map); at 40-59 also aresdend1, elvined1 and dglv2 and dglv3, whose
	                                       // way in crosses them (--brain-check prints the trade). Live 07:24-08:08 with 40: every
	                                       // helhound death was at 40-52 (4 on 2ndmiddle, 3 on aresdend1/elvined1, 1 on huntzone3), and 2ndmiddle
	                                       // paid levels 40-59 no more than their next best (40-49 32k/h against middleland 37k, 50-59 48k
	                                       // gross, about 40k net of deaths, against aresden 42k); dglv2 made 29k/h for levels 45-49 (0.13 h)
	int dummy_max_level = 10;              // d-197 "Low levels only": past this level a spot of training dummies (barracks dummy, attack_dummy) is not
	                                       // hunted while any spot of real monsters is open (1..50, the barracks' upper level limit, d-184); default
	                                       // spot_gate_min_level's, the level a bot is taken to hunt real monsters well from
	double spot_tie_share = 0.03;          // HH-0707: spots scoring within this share of the best are a tie: the lower route cost wins, then the one with fewer
	                                       // bots, then the random stretch (0..0.5; 0 off)
	// Death memory by spot (HH-0729, bot_survival.h): what a death counts against besides the spot it was at
	double death_map_kind_share = 0.5;     // a death by a kind counts this much against every spot on the same map that has that kind about it, roaming
	                                       // ones too (0..2; 0 off), so helhound deaths on 2ndmiddle weigh on its spots wherever they came
	double death_map_share = 0.1;          // a death farther than death_reach_tiles counts this much against every spot of its map (0..1; 0 off)
	double death_route_share = 0.5;        // HH-0783: a death on a map a route passes through counts this much against every spot beyond it (0..2; 0 off)
	int death_level_band = 10;             // a death at a level this far under the bot's now counts death_old_level_share (0..200; 0 off)
	double death_old_level_share = 0.3;    // ... of itself: it died as a weaker bot (0..1)
	double death_memory_seconds = 10800.0; // a death weighs 1 when it happens and exp(-age / this) after, age in the bot's play seconds (60..864000)
	int death_reach_tiles = 10;            // tiles round a spot a death counts against it (0..100)
	double killer_kind_share = 0.5;        // a death by a kind counts this much against every spot and target of that kind (0..2)
	double min_death_weight = 0.02;        // a death below this weight is forgotten (about 11.7 h of play at the default memory) (0..1)
	int max_deaths_kept = 40;              // the oldest deaths past this many are forgotten (1..1000)
	double danger_factor_base = 20.0;      // a danger divides a score by 1 + (this + danger_factor_per_caution x caution) x danger (0..1000)
	double danger_factor_per_caution = 20.0;   // (0..1000)
	int door_cost = 1;                     // what a door counts as in a route's cost (0..100)
	int max_route_failures = 3;            // door failures counted before a trip fails (1..20)
	int route_retry_ms = 2000;             // after a failed door, before planning again (100..60000)
	int monster_map_cost = 10;             // and passing through a map with random monsters, besides its door (0..1000)
	double danger_weight = 1.5;            // a score is multiplied by (1 - dangerous share) to this power (2 kept a level 30-45 warrior in town)
	double bad_end_weight = 1.0;           // a score is divided by 1 + this x the visits there that ended badly (faded)
	int bad_end_seconds = 180;             // a death this soon after a visit ended counts against that spot
	double bad_end_hp_share = 0.5;         // a flight or ring is a bad end only past this share of max HP lost since arrival (0..1)
	int bad_end_pack_breaks = 3;           // ... or this many pack break-offs in one visit (1..100)
	double bad_end_flight_share = 0.5;     // a costly flight or those break-offs count this much of a bad end (0..1)
	int level_band_margin = 1;             // leave a map this many levels before its upper limit (the server recalls past it)
	int unreachable_seconds = 900;         // a spot whose tiles cannot be walked to from where the bot arrives counts this long with no exp
	bool route_flee_books_map = true;      // HH-0773: driven off the way to a spot books that fled visit on every spot of its map, not only that
	                                       // one: 65 dglv2 plans in 1 h brought 3 arrivals, 30 flights and 13 deaths on the d1 floors, each new
	                                       // plan a fresh dglv2 spot behind the same way
	// HH-0773 route dangers: a walk on a map goes round where a monster it refuses spawns or was seen, and where a kind that killed it
	// killed it (live 03:18-03:28: 7 of 11 helhound deaths on 2ndmiddle were bots crossing its middle from a door to a spot)
	bool route_shun = true;                // off: walks plan the shortest way, through them
	int route_shun_spawn_margin = 4;       // tiles round a refused kind's spawn area (refuses_fight, by its spells for a mage)
	int route_shun_death_tiles = 10;       // tiles round where a kind killed it on this map, while its deaths by that kind weigh ...
	double route_shun_killer_min_danger = 0.25;   // ... this much (kind_danger; a fresh death is 0.5; 0..2)
	int route_shun_sight_tiles = 9;        // tiles round where a lethal monster the threat memory holds is predicted to be (a lightning
	                                       // reaches 9 across, 7 down; 0 none); how long it is held is risk.sight_memory_seconds (HH-0788)
	int route_shun_expansions = 20000;     // the search round them is cut off past this many tiles: the shortest way is walked instead ...
	double route_shun_area_factor = 1.0;   // ... or past this x the longest way round it would take, squared (a short walk gives up soon)
	int route_shun_fail_seconds = 60;      // a goal with no way round is walked the shortest way this long without a search, the areas unchanged
	bool route_shun_drop_tiers = true;     // no way round them all: round them without the sightings, then the spawn areas alone (live 04:53-
	                                       // 05:18: sightings and death squares walled in 7 of 12 helhound victims' walks, which then went plain)
	double route_shun_max_stretch = 1.8;   // and when the way round is longer than this x the shortest way ...
	int route_shun_slack_tiles = 20;       // ... plus this many tiles (a short walk takes a wider loop)
	int route_shun_refresh_ms = 1000;      // a hunt gives its navigator the areas afresh this often
	// Deep maps: how far from its town a bot goes with what it carries, and when it turns back
	int deep_free_doors = 1;               // spots up to this many doors from its town need no extra supplies
	int deep_fight_potions = 4;            // health potions it needs past them to fight its way back out, recall or not
	int deep_potions_per_door = 2;         // and more for each door past them, unless it can recall
	int deep_min_hunger = 40;              // with no food, hunger it needs to go past them
	int deep_walk_seconds_per_door = 75;   // the walk home a door, against logout.task_timeout_seconds (a leaving bot must make it)
	double deep_timeout_share = 0.8;       // of logout.task_timeout_seconds a walk home may take
	int deep_leave_potions = 2;            // on a deep map it turns back below this many health potions, recall or not
	int deep_leave_hunger = 25;            // or at this hunger with no food
	int drain_check_seconds = 5;
	bool deep_recall_on_leave = true;      // a leaving bot on a deep map reads a recall scroll rather than walk
	int recall_wait_ms = 12000;            // the scroll's teleport (or its refusal) is waited for this long
	// William (teleport_destinations, the city hall's paid teleport)
	bool william = true;
	int william_gold_reserve = 500;        // gold kept after paying
	int william_door_cost = 2;             // what the teleport counts as in a route's cost
	int william_min_saving = 5;            // it pays only when the route through the city hall costs this much less
	int william_answer_ms = 6000;          // the list or the teleport with no answer this long has failed
	int william_backoff_minutes = 30;      // no other trip after one failed
};

/// <summary>Fighting at the edge of a pack (HH-0686, d-167): how many monsters a bot lets stand at it, which targets it leaves for
/// pulling a pack, when it steps back to a wall or corridor and when it breaks off before its HP is low. Each key has its range; a
/// value outside it fails the load with one line per bad key.</summary>
/// <tags>bots.json, hunt, pack, threat</tags>
/// <remarks>Caution sets the limits: a limit is base - per_caution x caution, and a count above it (back-off) or at it (disengage)
/// acts. Attackers are monsters next to it that swung at it; closing ones moved closing_min_steps steps in a row towards it, the last
/// within closing_memory_ms (the stream names no aggro target, so closing is read from the moves). A threat share is the summed best
/// hits of those monsters against its HP now: weak monsters never count as a pack. The intelligence trait's mistakes here (a late
/// back-off, a closing monster missed, a target pulled from inside a pack) use these settings, no key of their own (d-182): a late
/// back-off waits half of back_off_cooldown_ms for a bright bot, up to twice it for a new player (the intelligence mistake size). A
/// pack or crowd episode (one slip roll) ends only after closing_memory_ms with the condition gone, so a count that flickers does not
/// roll again.</remarks>
struct pack_settings
{
	double max_adjacent_base = 3.0;          // attackers next to it a bold bot (caution 0) lets stand; it backs off past the limit (0.5..8)
	double max_adjacent_per_caution = 2.0;   // the limit falls by this x caution, never below 1 (caution 0.8: 1.4, so 2 attackers) (0..8)
	double back_off_min_threat_share = 0.1;  // ... and only when their best hits sum to this share of its HP (0..5)
	int back_off_min_tiles = 2;              // a back-off walks this many tiles ... (1..8)
	int back_off_max_tiles = 4;              // ... to this many (1..10), to the tile with the fewest open sides farthest from the pack
	int back_off_cooldown_ms = 6000;         // between back-offs (500..60000)
	int hold_ms = 3000;                      // at the back-off tile it waits this long for its target to come, then walks to it (500..20000)
	int closing_radius_tiles = 6;            // a monster closing in counts from this near (1..13, the view's reach)
	int closing_memory_ms = 1500;            // its last step towards the bot this recent (200..10000)
	int closing_min_steps = 2;               // steps towards the bot in a row (1..10): one step may be a wander
	int neighbour_radius_tiles = 2;          // a target's neighbours: other monsters this near it, which a pull may bring along (1..10)
	double idle_neighbour_weight = 0.5;      // an idle neighbour counts this much of a monster that joins in a pull (closing ones count
	                                         // in full); and when every target would bring a pack (a dense spawn) none is passed over (0..1)
	double edge_weight = 0.5;                // a target's value is divided by 1 + this x its neighbours: the edge of a group first (0..10)
	double disengage_base = 5.0;             // attackers plus closing monsters a bold bot breaks off at (1..20)
	double disengage_per_caution = 2.0;      // the limit falls by this x caution, never below 2 (caution 0.5: 4) (0..20)
	double disengage_min_threat_share = 0.25;// ... and only when their best hits sum to this share of its HP; a target that would bring
	                                         // such a pack is not pulled (0..5)
	int disengage_tiles = 8;                 // a break-off walks at least this far from the pack (3..20)
	int disengage_clear_tiles = 4;           // to a tile at least this far from every monster outside the pack, when one is found (0..13)
	int disengage_cooldown_ms = 10000;       // and takes no new target this long (it re-engages later) (1000..120000)
	int disengage_leave_count = 3;           // this many break-offs ... (1..20)
	int disengage_window_seconds = 300;      // ... within this long and it leaves the spot (10..3600)
	int summary_seconds = 300;               // the debug line of attackers-next-to-it counts comes this often, and at a hunt's end (10..86400)
	// Box-ins (HH-0697): a bot whose free sides (of the 8 round it, walkable and not stood on) fall this low with attackers next to it
	// walks out through one before the ring closes, in a defence too (and through any side that opens once a ring has closed); the
	// visit then counts as a bad end. Boxed in (none free) it
	// fights the attacker with the least HP left to open one. A late walk-out (a slip) waits as a late back-off does
	int box_in_free_sides = 2;               // free sides at or below which it walks out (0..7; 0: only a closed ring is acted on)
	int box_in_min_adjacent = 3;             // ... with this many attackers next to it or more (1..8)
	// HH-0754, the late back-off's and late walk-out's sizes (d-167): each waits back_off_cooldown_ms times its mild (a bright bot) up to its
	// gross (a new player)
	double back_off_slip_mild = 0.5;         // (0..5)
	double back_off_slip_gross = 2.0;        // (0..5)
	double box_in_slip_mild = 0.5;           // (0..5)
	double box_in_slip_gross = 2.0;          // (0..5)
	// Leaves and boxes (HH-0736): a monster it just left is not taken again while a fresh one stands next to it, and a monster that
	// hits it is not answered for this long after a leave unless nothing else stands next to it. Boxed in with no side opening, it
	// reads a recall scroll
	int leave_cooldown_ms = 20000;           // after any leave (1000..600000)
	int leave_cooldown_pack_ms = 45000;      // after a pack leave: a ring closing, a pack aggroed (1000..600000)
	int boxed_recall_seconds = 30;           // boxed in (no free side) this long, it reads a recall scroll; 0: never (0..600)
	// HH-0736 (live, 200 bots: one leave 147 times a minute): a walk out of a closing ring takes no target, and a hit does not turn it,
	// until the walk ends or this long has passed (finished walk-outs took 4.3 s at the median, 8.8 s at most). With no side free the
	// break-out pick still runs
	int ring_walk_hold_ms = 8000;            // (0..30000; 0: off)
	int ring_walk_stall_ms = 1000;           // ... but a walk-out with no step confirmed this long after its start, or the bot at its retreat
	                                         // line, ends the hold: it defends itself where it stands (100..10000; a step took about 0.5 s live)
};

/// <summary>The hunt between fights (HH-0670): a player puts the weapon away while walking or waiting at a spot, and draws it to fight.
/// Combat mode makes the server refuse a party ask and a trade (party_manager.cpp, item_manager.cpp), so a bot that keeps it on is never
/// asked. Each key has its range; a value outside it fails the load.</summary>
/// <tags>bots.json, hunt, combat mode</tags>
/// <remarks>Never while a monster attacks or closes in (the pack threat count) and never inside a danger zone; a hit while sheathed is
/// answered at once (the swing draws the weapon). Which bots sheathe comes from sociability: a bot sheathes when its sociability is at
/// least 1 - sheathe_share, so some keep the weapon out as players do. The delay is sheathe_idle_ms x (1 + caution): a careful bot waits
/// longer, and the bots do not all sheathe at once.</remarks>
struct hunt_settings
{
	bool sheathe_between_fights = true;
	int sheathe_idle_ms = 4000;           // idle (no fight, no hit) this long before the weapon goes away, times 1 + caution (500..120000)
	double sheathe_share = 0.7;           // about this share of bots sheathe: those with sociability at least 1 - share (0..1)
	// Prey on the way (HH-0700): see bot_tasks_hunt.h's Detours remark
	int detour_from_spot_tiles = 15;      // farther than this from the spot's rectangle, prey is a detour (0..500)
	double detour_value_floor = 0.6;      // a detour's prey is taken only at this share of the spot's prey's value at the same distance or
	                                      // more, unless it attacks the bot (0..1; 0 takes any)
	int detour_shun_tiles = 9;            // HH-0773: no detour prey while a monster it would not fight (refuses_fight) is closer than this to it
	                                      // or to the prey (near_shunned; a caster judged by its spells); 9 is the server's NPC spell reach
	                                      // (0..30; 0 off). 18 of 28 deaths in 20 min were bots that fought zombies in 2ndmiddle's helhound
	                                      // belt 60-170 tiles short of their spot
	int view_edge_tiles = 1;              // no prey this many tiles inside the edge of the server's view (+-12 x +-9), unless it attacks (0..5)
	int lost_place_tiles = 6;             // prey that went out of sight: none within this many tiles of where it was last seen ... (0..20)
	int lost_place_cooldown_ms = 120000;  // ... for this long, unless it attacks (0..600000; 0 off)
	int lost_loop_count = 4;              // targets lost out of sight with no swing within lost_loop_window_ms that make it ask (2..50)
	int lost_loop_window_ms = 60000;      // (5000..600000)
	// Chased (HH-0701): see bot_tasks_hunt.h's Chasers remark
	int flee_walk_max_tiles = 16;         // a walk away from what hits it (or from a pack) takes a spot tile at most this far from the bot,
	                                      // else a tile round it its walk's own distance + 3 off (10..100; raised to pack.disengage_tiles
	                                      // at load when below it)
	int chaser_late_ms = 2000;            // a slip answers a chaser while the hunt wraps up this much late, times chaser_slip_mild..gross (0..2500)
	double chaser_slip_mild = 0.5;        // (0..5) HH-0754: the late answer's size for a bright bot ...
	double chaser_slip_gross = 2.0;       // (0..5) ... and for a new player
	// Hitters it cannot beat (HH-0703): see bot_tasks_hunt.h's Hitters remark
	int defend_retreat_tiles = 10;        // a walk away from what hits it while not fighting ends at least this far from it, and past its
	                                      // target search range (6..30)
	bool unbeatable_hitter_escape = true; // a monster hitting it that the scan will not take asks the brain for an escape
	int unbeatable_hits_before_escape = 2; // ... at this many hits by such monsters within unbeatable_hit_window_ms; walks away before (1..10)
	int unbeatable_hit_window_ms = 20000; // (3000..120000)
	int unbeatable_slip_max_hits = 3;     // a slip (d-182) waits 1 more hit for a bright bot, up to this many for a new player (1..10)
	int travel_hit_grace_ms = 600;        // an HP fall on the way waits this long for the spell that names its caster (the damage comes first)
	                                      // before it walks on (0..3000)
	// Leash, contest and crowd (HH-0740): prey it would leave at 0 swings is not picked, and it stays near its spot
	int leash_tiles = 12;                 // once at the spot, prey farther than this from its rectangle is not taken, nor followed (0..200; 0 off)
	int leash_recentre_losses = 2;        // targets lost out of sight with no swing within lost_loop_window_ms that send it back to the spot's centre
	                                      // (1..20)
	int contest_tiles = 6;                // prey with another player this near it, and no farther from it than the bot, is passed over (0..12; 0 off)
	                                      // (6, live at 200 bots: 95% of courtesy leaves were races another bot won, its pick 5 tiles off at the median)
	int contest_active_ms = 10000;        // HH-0767: only a player who stepped, swung or cast within this long counts for contest_tiles; an idle one
	                                      // does not (0..300000; 0 counts every player)
	int crowd_players = 4;                // a roam tile with this many other players or more within crowd_radius_tiles is passed over (1..50)
	int crowd_radius_tiles = 6;           // (1..20); the same radius counts the players about the spot for travel.crowd_spot_players
	// HH-0754, the dawdle after a kill (d-167): a slip stands dawdle_min_ms..dawdle_max_ms at its pause_scale, times dawdle_slip_mild (a
	// bright bot) up to dawdle_slip_gross (a new player)
	int dawdle_min_ms = 1000;             // (0..60000, not above dawdle_max_ms)
	int dawdle_max_ms = 5000;             // (0..60000)
	double dawdle_slip_mild = 0.5;        // (0..5)
	double dawdle_slip_gross = 2.0;       // (0..5)
	// HH-0755: a fight left on fight_overrun is reported as unkillable only when the monster outlived this share of its most HP plus the
	// most it can heal in the fight (unkillable_damage); short of it the bot fought too slowly, and only a log line says so (0..10; 0 reports all)
	double unkillable_damage_share = 1.0;
	int unkillable_zero_damage_attacks = 5; // ... or when this many landed casts and swings did no damage at all (0..100; 0 off)
	// HH-0763: prey its hands (or spells) would hurt slower than this many times its average regeneration is not taken, and a caster
	// out of casts does not turn to such hands: it leaves the target (0..10; 0 off). Bare hands do about 0.3 damage/s against 0.4 HP/s
	double min_damage_over_regen = 1.5;
	int regen_check_seconds = 10;         // a fight is measured against that regeneration after this long, and twice its expected time (1..120)
	// HH-0771, critical strikes (see bot_tasks_hunt.h judge_critical): with its weapon's skill at 100 and a charge left, a hunt swing is a
	// critical at a hard target (any one trigger below), never at prey its HP left lets it finish in critical_easy_swings, and never into the
	// reserve outside an emergency. Charges refill one about every 13 s up to level / 10 (connection_monitor.cpp), so a bot holds few.
	bool critical_strikes = true;         // off: every swing is plain
	int critical_reserve = 1;             // charges kept for an emergency (0..20)
	double critical_kill_seconds = 20.0;  // hard: the pick's expected time to kill is this long or more (0..600; 0 off)
	int critical_hp = 500;                // hard: the monster's average HP is this much or more (0..100000; 0 off; a beholder 550)
	double critical_risk = 0.3;           // dangerous: the fight was expected to cost this share of its HP or more (0..1; 0 off)
	int critical_easy_swings = 3;         // no critical at a target its HP left would fall to in this many swings (0..50)
	double critical_emergency_hp_share = 0.4; // emergency: defending or boxed in below this share of its HP, any target past the easy test
	                                          // gets one, the reserve included (0..1; 0 off)
};

/// <summary>The escape (HH-0693): how long an NPC's swing at the bot's own tile, from any range, marks it as an attacker. That attacker
/// counts in the threat (potions, the escape, the hunt's retreat) and the flight runs from it; a defence walks away from it (it fights
/// back only at prey next to it that it can beat). The same window is how long a monster next to it counts as attacking it
/// (hunt_task::attacks_me). A monster's spell that lands within cast_hit_radius_tiles of the bot marks its caster the same way (HH-0703).
/// A key outside its range fails the load.</summary>
/// <tags>bots.json, survival, escape</tags>
/// <remarks>Facts that are not behaviour stay in code: the server's 10 s recall lock after a hit (item_manager.cpp), the flight's leg
/// lengths (bot_tasks_survival.h). No intelligence slip reads attacker_memory_ms: a bright bot and a new player see the same attackers.
/// The burst keys (HH-0702) let the escape and the health potion weigh the damage coming in, not only the HP left: once the HP lost
/// within burst_window_ms reaches burst_min_share of the maximum (a burst; smaller hits never move a line), the rules read HP minus the
/// damage expected over burst_lookahead_rounds. That expectation is the window's damage rate, floored by a prior from the threat (the
/// best hits next to it and hitting it, times burst_threat_weight, plus those of monsters closing in, times burst_closing_weight) until
/// burst_min_hits hits measure it (best hits overstate). A fall with nothing left to deal more (no threat, nothing closing, no attacker)
/// is no burst. A slip (d-182, the one intelligence curve) misreads a burst once per episode (an episode ends after burst_window_ms with
/// no burst): it sees three quarters of it for a bright bot, none for a new player; intelligence 1 draws nothing. The potion's lethal
/// test reads one round of the foreseen damage. burst_lookahead_rounds 0 turns the rule off.</remarks>
struct escape_settings
{
	int attacker_memory_ms = 3000;        // an NPC that swung at the bot this recently is an attacker wherever it stands (500..15000)
	int leg_retry_ms = 250;               // boxed in (no tile to flee to), the next flight leg is tried this much later, not every tick
	                                      // (50..5000)
	int leg_shun_max_tiles = 7;           // HH-0738: a flight leg keeps its tile and its straight line clear of each monster in view it does not
	                                      // run from by that monster's target search range, at most this many tiles (a helhound looks 7); with
	                                      // no such leg it takes one as before; 0 turns it off (0..15)
	int door_flight_max_tiles = 12;       // HH-0773: an escape that cannot recall now (the 10 s damage lock, or no scroll or spell) runs through a
	                                      // door this near instead of a flight leg: the server's door takes no damage lock (teleport_handler.cpp
	                                      // request_teleport_auth_handler), and 5 of 12 helhound deaths 04:53-05:18 were flight legs under their
	                                      // spells. Never a deeper floor, the enemy town, a map it ran from this escape, one over its map
	                                      // out-hit limit or one that refuses its level; one run an escape unless from a shallower map; 0 off (0..40)
	int door_flight_seconds = 8;          // a door run not through in this long gives way to the flight legs (2..120)
	int door_flight_stall_ms = 2000;      // a door run that took no step in this long gives way to the flight legs (500..10000)
	double burst_lookahead_rounds = 2.0;  // rounds of expected damage the escape and the potion look ahead; 0 turns the burst rule off (0..5)
	int burst_round_ms = 1000;            // one round of blows, for the rate and the threat prior (300..3000)
	int burst_window_ms = 2000;           // the damage taken within this long is measured; read as at least one round (500..10000)
	double burst_min_share = 0.2;         // a burst: HP lost within the window at least this share of the maximum (0.01..1)
	int burst_min_hits = 3;               // hits within the window before the measured rate replaces the threat prior (1..16)
	// HH-0754, the slips' sizes (d-167): a misread burst is seen as this share of it, burst_slip_mild (a bright bot) to burst_slip_gross
	// (a new player); a late potion or cure waits one more reaction time times late_use_slip_mild up to late_use_slip_gross
	double burst_slip_mild = 0.75;        // (0..1)
	double burst_slip_gross = 0.0;        // (0..1)
	double late_use_slip_mild = 1.0;      // (0..10)
	double late_use_slip_gross = 3.0;     // (0..10)
	double burst_threat_weight = 0.5;     // the prior's share of the best hits next to it and hitting it (0..2)
	double burst_closing_weight = 0.25;   // ... and of the best hits of monsters closing in (0..2)
	int cast_hit_radius_tiles = 1;        // a monster's spell landing this near the bot hits it (HH-0703: world_view::on_npc_cast; the bot may
	                                      // have stepped since the cast) (0..3)
	// Poison and potions (HH-0727, d-192): drink and cure first, run last, back to the hunt at once
	int drink_potions = 2;                // health potions the flight rule counts as drunk within the look-ahead before it runs; 0: it runs
	                                      // on the foreseen HP alone, drinking or not (0..5)
	double drink_flee_share = 1.0;        // of the flee line: the foreseen HP after those potions must still be under this share of it to run
	                                      // (0..1)
	bool drink_to_rest = true;            // hurt out of a fight with health potions held, it drinks one rather than rest to regenerate (a rest is
	                                      // for a bot with none and no shop near)
	double drink_floor_share = 0.25;      // of the flee line: under it with a hit that outweighs the HP at hand it runs whatever potions it
	                                      // holds, a drink being paced by reaction and cooldown (0..1)
	bool cure_quick = true;              // a poisoned bot reaches for its cure with the quick reaction (150-450 ms), not the calm one
	double resume_margin = 0.05;          // an escape's rest (and a poisoned rest) ends this share of the maximum HP above the rest line, so the
	                                      // hunt resumes as soon as it is over the fight threshold (0..0.5)
	// Where an escape with no recall rests (HH-0738, d-193): not on the monster map where it fled, unless far from town and shop
	int rest_safe_tiles = 14;             // a rest site is safe when no monster in view stands within this many tiles; else it walks toward its
	                                      // town by the doors first (4..40)
	int rest_haven_seconds = 120;         // that walk to the town's door ends after this long and the escape rests where it is (10..600)
	double rest_defend_min_share = 0.4;   // resting under this share of the maximum HP, a monster hitting it is run from again (a fresh set of
	                                      // flight legs), never fought (0..1)
	int rest_reflee_max = 3;              // such runs in one escape; after them (or with no leg to run) the defence answers as before (0..10)
	// No waiting to regenerate (HH-0728, d-193): a rest is for a bot far from any shop, and never a long one
	int rest_max_seconds = 45;            // a rest (an escape's or a plain one) ends after this long; the planner picks its next task (5..600)
	int rest_pause_seconds = 90;          // after such a cap no rest starts for this long: it restocks (no health potion, a shop to buy at) or hunts on (0..1800)
	int rest_shop_tiles = 100;            // with no health potion, a shop whose first door is within this many tiles is a trip, not a rest (0..1000)
	// The server's recall lock (HH-0732): it refuses a scroll within 10 s of damage by a swing or spell and keeps the scroll
	int recall_lock_ms = 10000;           // no scroll is read this long after a hit or a refused scroll; the server's value (1000..60000)
	int recall_try_max_ms = 3000;         // a hunt's leaving recall that cannot send its scroll gives up after this long (500..30000)
	int recall_lock_wait_max_ms = 4000;   // a hunt's leaving recall waits out a lock with at most this long left, else it ends without the scroll (0..30000)
	// The lines a bot's caution sets (d-167, HH-0710): each is base + per_caution x caution (caution 0..1), a share of its maximum HP unless noted
	double potion_hp_base = 0.40;         // it drinks a health potion under this (0..1)
	double potion_hp_per_caution = 0.20;  // (0..1)
	double flee_hp_base = 0.25;           // it runs under this (0..1)
	double flee_hp_per_caution = 0.10;    // (0..1)
	double rest_below_hp_base = 0.55;     // out of a fight it rests under this (0..1)
	double rest_below_hp_per_caution = 0.25;   // (0..1)
	double rest_until_hp_base = 0.85;     // and rests up to this (0..1)
	double rest_until_hp_per_caution = 0.10;   // (0..1)
	double logout_hp_base = 0.60;         // it logs out hurt below this (0..1)
	double logout_hp_per_caution = 0.20;  // (0..1)
	double mana_share = 0.30;             // it drinks a mana potion under this share of its maximum mana (0..1)
	double stamina_share = 0.15;          // and a revitalizing one under this share of its maximum stamina (0..1)
	int eat_hunger_base = 25;             // it eats at this hunger or less ...
	int eat_hunger_per_caution = 15;      // ... plus this x caution, rounded (0..100 each)
	double fight_wound_threat_multiple = 2.5;   // fighting, a potion is wanted when its HP is under this x the damage of the blows at it (0..10)
	double scratch_potion_share = 0.5;    // a potion is no use for a scratch: it needs the HP missing to be this share of the smallest potion's heal (0..1)
	// The reaction time before it uses an item (d-076 pacing) and its pause after one
	int quick_reaction_min_ms = 150;      // a critical need, or a poisoned bot's cure (cure_quick), is answered within min..max (0..5000)
	int quick_reaction_max_ms = 450;      // (0..5000)
	int calm_reaction_min_ms = 300;       // any other need, stretched by the pause trait (0..10000)
	int calm_reaction_max_ms = 1200;      // (0..10000)
	double pause_scale_min = 0.5;         // the pause trait stretches the calm reaction by a factor held within these (0.1..10)
	double pause_scale_max = 3.0;         // (0.1..10)
	int after_use_min_ms = 150;           // after an answer to a use the next waits 100 ms plus min..max (0..5000)
	int after_use_max_ms = 500;           // (0..5000)
	int use_answer_timeout_ms = 3000;     // a use with no answer this long is given up (500..30000)
	int refusal_backoff_min_s = 10;       // a kind the server kept (or did not answer) is not tried again for min..max seconds (0..600)
	int refusal_backoff_max_s = 30;       // (0..600)
	int escape_cooldown_ms = 20000;       // no new escape this soon after the last, whatever it is doing now (0..600000)
	int escape_min_rest_ms = 10000;       // an escape that broke contact rests this long before another may replace it (0..600000)
};

/// <summary>Level-up points (HH-0665, HH-0733): when a bot spends its points, how long it may sit on them, and how it asks again after the
/// server refused. A key outside its range, or a minimum above its maximum, fails the load.</summary>
/// <tags>bots.json, stats, level-up points</tags>
/// <remarks>Each pacing delay is drawn between its minimum and maximum and stretched by the pause trait. The grace replaces the old
/// 6-minute cap on a busy bot's wait.</remarks>
struct stats_settings
{
	int spend_grace_seconds = 30;         // points unspent this long are spent at once, fighting or not (0..3600)
	int refusal_retry_seconds = 20;       // a refused or unanswered stat request is asked again after this (1..3600)
	int refusal_slow_after = 3;           // refusals in a session before the wait grows to refusal_slow_seconds (1..1000)
	int refusal_slow_seconds = 300;       // the wait between tries after that (1..3600)
	int spend_after_level_up_min_ms = 4000;    // a batch is due this long after a level-up (0..600000)
	int spend_after_level_up_max_ms = 40000;
	int spend_after_login_min_ms = 15000;      // ... after a login that finds points waiting (0..600000)
	int spend_after_login_max_ms = 90000;
	int spend_between_batches_min_ms = 4000;   // ... after a batch the pool outlasted (0..600000)
	int spend_between_batches_max_ms = 15000;
	int quiet_after_hit_ms = 8000;        // a hit this recent counts as a fight: points wait, and a city hall trip (0..600000)
	int stat_answer_timeout_ms = 10000;   // no change in the stats within this is a refusal (1000..120000)
};

/// <summary>Idle accounting (HH-0728, d-193): a bot sitting still longer than a player would is logged and counted. A key outside its range
/// fails the load.</summary>
/// <tags>bots.json, idle, report</tags>
struct idle_settings
{
	int log_seconds = 20;                 // a rest or mana wait at least this long logs one "idle" line and counts (1..3600)
};

/// <summary>Hostile units it will not fight (HH-0695): a war unit or guard of the other town (of any town once it is a criminal) is a
/// danger zone round where it stands. A bot keeps out of it: no path, roam or flight tile inside, no target in or next to it, and a bot in
/// it or that sees one closing walks away. A key outside its range fails the load.</summary>
/// <tags>bots.json, survival, hazard, war units, guards</tags>
/// <remarks>Who is hostile is the server's rule, not behaviour, and stays in code (bot_planner.h hostile_unit). The zone's radius is the
/// unit's attack range, or its target search range when keep_out_of_notice and that is larger (a unit walks up to what it notices), plus
/// margin_tiles. A slip (HH-0688, d-182: the one intelligence curve) misjudges a zone short by one tile for a bright bot, down to the
/// unit's attack range + 1 for a new player, rolled once each time a unit comes into view; intelligence 1 draws nothing. Hazard flights count with the pack's
/// break-offs towards pack.disengage_leave_count, so a spot it keeps being driven off ends as a fled visit.</remarks>
struct hazard_settings
{
	int margin_tiles = 1;                  // tiles past the unit's reach the zone runs (0..10)
	bool keep_out_of_notice = true;        // the reach is its target search range when larger than its attack range
	int closing_buffer_tiles = 3;          // a unit walking at it counts from this far outside its zone (0..10)
	int flee_slack_tiles = 2;              // a step away walks at least this far outside the zone, and past the closing band always (0..10)
	int step_aside_cooldown_ms = 10000;    // a task other than a hunt is dropped to step aside at most this often (1000..120000)
	int through_zone_refusal_ms = 30000;   // a walk stepped aside from on a path through a zone (no way round) is refused this long (1000..600000)
	int max_door_waits = 30;               // doors held by a hostile unit in a row (2 s apart) before a trip fails (1..600)
	// HH-0754, the misjudged zone (d-167): a slip reads a monster's zone reach_slip_mild tiles short (a bright bot) up to the most it can
	// (a new player: down to the unit's attack range + 1, the zone's floor)
	double reach_slip_mild = 1.0;          // (0..10)
};

/// <summary>Risk (HH-0786, d-167): the bot's threat memory (HH-0788, bot_threat.h), its exit discipline (HH-0791) and, later, the other
/// intelligence pillars. Each key has its range; a value outside it fails the load with one line per bad key.</summary>
/// <tags>bots.json, risk, threat memory, exit</tags>
/// <remarks>The memory keeps every monster the bot saw, per map, for sight_memory_seconds after it was last seen, through escapes and
/// doors alike; a hunt's walks round the lethal ones (travel.route_shun_sight_tiles), a flight leg shuns where they are predicted to be,
/// and a hunt takes no prey a lethal one would reach before the fight ends plus contact_margin_seconds. A hunt at its spot keeps an exit
/// plan (a recall scroll, the nearest door within exit_door_max_tiles, or a walk; plan_exit) and leaves by it when a lethal mark would
/// reach it within the exit's time plus contact_margin_seconds, or when its HP is under exit_hp_reserve x the damage the run out would
/// take (exit_check). The run's time is movement.run_step_interval_ms a tile.</remarks>
struct risk_settings
{
	int sight_memory_seconds = 120;        // a mark is kept this long after it was last seen (1..3600)
	int predict_max_steps = 6;             // a mark out of sight is walked on along its heading at most this many steps (0..30)
	double contact_margin_seconds = 4.0;   // no prey whose fight a lethal mark would reach within its time plus this; a hunt leaves when one
	                                       // would reach it within its exit's time plus this (0..60)
	int max_marks = 64;                    // the memory's cap; the harmless and the oldest go first (1..1000)
	int standing_steps = 2;                // a mark that has not stepped for this many of its step times stands: no heading (1..20)
	// HH-0791, exit discipline
	double exit_hp_reserve = 1.5;          // a hunt leaves when its HP is under this x the damage its run to the exit would take (1..10)
	int exit_refresh_ms = 3000;            // the exit plan's door is looked for again this often (250..60000)
	int exit_door_max_tiles = 30;          // the farthest door an exit plan runs for; a walk out counts this many tiles (0..200)
	int recall_read_ms = 1500;             // from the choice to the recall's teleport: the reaction, the read and the server's answer;
	                                       // unverified (0..10000)
	int learned_hit_samples = 3;           // a monster's damage a hit learned from this many kills replaces its npc_configs average (1..100)
	int exit_sight_ms = 1000;              // a mark counts in full for an exit only when seen this recently (about a step); its weight then fades
	                                       // to none over as long again, and a mark the view should show but does not is dropped (200..60000)
	int exit_cool_off_seconds = 300;       // a map left for a lethal mark closing is not chosen again for this long (0..3600)
	int exit_door_seconds = 15;            // an exit door run that has not left the map by then is given up (1..120)
};

/// <summary>Exploration of the present (HH-0792, d-205, bot_explore.h): what a bot believes is about each place now, from its own looks,
/// fading with age back to the rough prior (a spot's mix). Each key has its range; a value outside it fails the load with one line per
/// bad key.</summary>
/// <tags>bots.json, explore, belief, crowd, surprise</tags>
/// <remarks>A place is a cell of cell_tiles square, small against the view (23 x 15), so a look shows most cells whole. A look counts the
/// monsters, the lethal ones and the players in the part of each cell its view shows; its weight is that part's share of the cell,
/// halved every half-life, and it replaces a belief only when it shows at least as much as that belief still weighs (a thin strip at the
/// view's edge as the bot walks off does not drain it). A spot's crowd (travel.crowd_spot_players, crowd_penalty) is the players expected
/// about it now. At a spot the bot compares what it expected when it chose with what it sees: a difference of surprise_min_count or more
/// and surprise_threshold of the expectation is a thought; a crowd that costs the spot more than replan_value_share of the score it chose
/// by sends it to choose again, once a hunt, and the spot is not chosen again for crowd_cool_off_seconds.</remarks>
struct explore_settings
{
	int cell_tiles = 5;                      // a place's side in tiles (2..20)
	int monster_half_life_seconds = 300;     // a look's weight on the monsters it showed halves this often (10..7200)
	int player_half_life_seconds = 600;      // and on the players (10..7200): a crowd farming a spot stays a while
	int max_beliefs = 1024;                  // places kept (about 100 bytes each); past it the forgotten and then the least confident go
	                                         // (64..100000)
	int crowd_cool_off_seconds = 300;        // a spot left for a crowd is not chosen again for this long (0..3600)
	double surprise_threshold = 0.5;         // a difference of this share of the expectation (at least 1) is a surprise (0.1..10)
	int surprise_min_count = 2;              // and of at least this many monsters or players; one lethal monster always is (1..50)
	double replan_value_share = 0.2;         // a crowd that drops the spot's crowd factor by more than this share re-plans (0.01..1)
};

/// <summary>PvP (HH-0672, d-168: bots pick their fights as players do): when a bot starts a fight with a player, answers one or runs, and
/// what it remembers of the players it fought (bot_pvp.h). Each key has its range; a value outside it fails the load with one line per bad
/// key.</summary>
/// <tags>bots.json, pvp, grudges</tags>
/// <remarks>
/// - Hoster switches: start_fights off stops every fight a bot would start (it still answers an attack); attack_bots off stops a bot
///   starting one with another of the host's bots; allow_crimes on lets a bot whose aggression reaches crime_min_aggression kill where
///   the kill is a crime (never on a map of its own town, where 2.20 jails, d-170).
/// - The odds (pvp_odds): its power over the target's, each a product of level (the target's is read from its gear, never seen), worn
///   gear (1 + the worn items' sell prices / gear_price_unit), HP (the target's from the damage seen on it), numbers on each side within
///   numbers_radius, and its record against that player; each factor raised to its weight.
/// - The lines: start_odds and answer_odds for a bot of middling aggression and caution, times exp(caution_weight x (caution - 0.5) -
///   aggression_weight x (aggression - 0.5)); a grudge moves the start line by grudge_seek, down for an aggressive bot, up for a timid one.
/// - A slip (HH-0688, d-182: the one intelligence curve) reads a target's odds misjudge_mild (a bright bot) up to misjudge_gross (a new
///   player) times better than they are; intelligence 1 draws nothing.
/// The 2.20 rules themselves (who may hit whom where, what is a crime) are facts, not behaviour, and stay in code (pvp_verdict_of).
/// </remarks>
struct pvp_settings
{
	bool start_fights = true;
	bool attack_bots = true;
	bool allow_crimes = false;
	int scan_ms = 1500;                    // how often the players in view are weighed (250..60000)
	int numbers_radius = 8;                // players this near count on each side (1..15)
	double start_odds = 1.5;               // the odds a middling bot needs to start a fight (0.1..20)
	double answer_odds = 0.8;              // the odds it needs to fight back rather than run (0.05..20)
	double aggression_weight = 1.5;        // (0..10)
	double caution_weight = 1.0;           // (0..10)
	double min_aggression = 0.25;          // below this a bot never starts a fight (0..1)
	double crime_min_aggression = 0.85;    // with allow_crimes, a bot this aggressive accepts a crime (0..1)
	int start_min_level = 80;              // below this level a bot never starts a fight; its focus is levelling (d-209) (1..400)
	int start_full_level = 180;           // from here up its readiness to start one is whole; between, it ramps up (1..400)
	double level_weight = 1.0;             // the exponents of the odds' factors (0..5)
	double gear_weight = 0.7;
	double hp_weight = 1.0;
	double numbers_weight = 1.0;
	double record_weight = 0.5;            // its wins and losses against that player
	double gear_price_unit = 20000.0;      // (1..10000000)
	double grudge_seek = 0.5;              // (0..5)
	double grudge_avoid = 1.0;             // a timid bot it would not fight leaves its hunt when a player with this much grudge is in view (0..100)
	double grudge_memory_hours = 6.0;      // a grudge fades by e every this much play (0.1..1000)
	int max_grudges = 30;                  // players remembered (1..1000)
	int attack_memory_seconds = 60;        // hits from one player closer together than this are one attack in its grudge (5..3600)
	int fight_cooldown_seconds = 30;       // after a fight it starts no new one this long (0..3600)
	int target_cooldown_seconds = 300;     // nor one with the same player (0..86400)
	int max_fight_seconds = 120;           // a fight is left after this (10..3600)
	int approach_timeout_seconds = 20;     // a target not reached in this is left (2..300)
	double leave_odds_share = 0.6;         // mid-fight, odds under this share of its line end the fight (0..1)
	int kill_credit_ms = 3000;             // its target died this soon after its last blow: its kill (500..20000)
	int loot_window_ms = 6000;             // after its kill, how long it picks up the victim's drop (500..60000)
	int hit_landing_ms = 1200;             // its swing landed when the target's hits rise this soon after it (200..5000)
	int damage_window_ms = 10000;         // a target's HP reads from the damage seen on it this recently: players drink and heal (1000..120000)
	double misjudge_mild = 1.2;            // (1..10)
	double misjudge_gross = 2.5;           // (1..20)
};

/// <summary>Chat (HH-0670, d-172, d-159: sparse and natural, never spam): shouts backed by the bot's real bag, needs and plans, idle local
/// lines, and replies to whispers and to nearby lines that name it, all from bot-chat.json's templates. Each key has its range; a value
/// outside it fails the load with one line per bad key.</summary>
/// <tags>bots.json, chat, shout, whisper</tags>
/// <remarks>The server's shout gate (level above 10, 5 SP: chat_handler.cpp; a failed gate silently goes local) and the 90-byte line stay
/// in code (bot_chat.h). Chances are per check, times the chattiness trait (0..1). A slip (HH-0688) misreads a message's intent (the
/// runner-up intent) or misprices an advertised item by up to trade.value_slip_share; no key of its own (d-182).</remarks>
struct chat_settings
{
	bool enabled = true;
	// Shouts (d-172): what it sells, wants, a party, help
	int shout_check_seconds = 60;          // how often a shout is considered (10..3600)
	double shout_chance = 0.1;             // the chance at a check, times chattiness (0..1)
	int shout_spacing_minutes = 20;        // at least this long between two shouts of one bot (1..1440)
	int shout_weight_sell = 4;             // the kinds a shout is drawn from, among those its state backs (0..100)
	int shout_weight_buy = 2;
	int shout_weight_party = 2;
	int shout_weight_help = 1;
	// Idle local lines
	int local_check_seconds = 120;         // (10..3600)
	double local_chance = 0.08;            // times chattiness (0..1)
	int local_spacing_minutes = 10;        // (1..1440)
	// Replies
	double reply_chance_base = 0.6;        // the chance it answers a line addressed to it: base + per_chattiness x chattiness, at most 1
	double reply_chance_per_chattiness = 0.6;
	int reply_delay_min_ms = 2500;         // reading the line, then typing (0..120000)
	int reply_delay_max_ms = 8000;
	int reply_ms_per_char = 90;            // typing time a character of the reply (0..1000)
	int sender_cooldown_seconds = 45;      // never two replies to one sender closer than this (also ends reply chains between bots) (5..3600)
	int sender_max_replies = 4;            // replies to one sender within reply_window_minutes (1..100)
	int max_replies = 8;                   // replies to anyone within reply_window_minutes (1..1000)
	int reply_window_minutes = 30;         // (1..1440)
	int whisper_answer_ms = 4000;          // a /to the server does not answer with whisper mode this long: the reply is dropped (500..30000)
	int ad_memory_minutes = 15;            // an advertised sale or purchase stands this long for a trade (1..240)
	int social_hold_seconds = 60;          // a player who asks it to trade or party: it puts its weapon away and starts no fight this long (0..600)
	int hold_cap_seconds = 180;            // holds granted within hold_window_minutes add up to this at most (0..3600)
	int hold_window_minutes = 10;          // (1..120)
	double sell_price_margin = 1.25;       // a sell shout asks the item's value times this (1..10)
	double buy_price_margin = 0.8;         // a buy shout offers its value times this (0.1..1)
};

/// <summary>Parties (HH-0670, d-179: social, as players do; whoever accepts leads). Each key has its range; a value outside it fails the
/// load with one line per bad key.</summary>
/// <tags>bots.json, party</tags>
/// <remarks>The server's party cap (8) and its refusals stay in code. RequestPartyInvite asks to join the named player's party; the
/// server has no timeouts, so the bot always answers an ask, withdraws its own unanswered one and leaves on a spot change or a logout.</remarks>
struct party_settings
{
	bool enabled = true;
	int ask_check_seconds = 30;            // how often a bot at a hunting spot, between fights, looks for someone to party with (5..3600)
	double ask_chance = 0.15;              // the chance it asks at a check that found someone to ask, times sociability (0..1)
	int miss_log_seconds = 300;            // a debug line of why its checks asked no one (counts per reason) comes this often at most (10..86400)
	// The invite (d-179, as players do): with nobody it can ask, but someone near in combat mode and not fighting, it whispers a
	// party.invite line with its own weapon away and waits for their ask; never while threatened, cut short when attacked
	bool invite_enabled = true;
	int invite_wait_seconds = 25;          // waits sheathed this long for the ask (a hold, under chat.hold_cap_seconds), then hunts on (5..120)
	int invite_fight_memory_seconds = 5;   // a player with a fight sign (their swing or a monster's at them) this recent is fighting (1..60)
	int invite_target_cooldown_seconds = 300;   // one invite to a player from any bot of the host this long (10..86400)
	int ask_radius_tiles = 8;              // only a player this near, out of combat mode (1..15)
	int ask_cooldown_minutes = 10;         // one ask per player this long (1..1440)
	int ask_timeout_seconds = 30;          // an unanswered ask is withdrawn after this (5..600)
	double accept_base = 0.3;              // the chance it accepts an ask: base + per_sociability x sociability, at most 1 (0..1)
	double accept_per_sociability = 0.7;   // (0..1)
	int answer_delay_min_ms = 1500;        // (0..60000)
	int answer_delay_max_ms = 6000;
	int answer_wait_seconds = 20;          // an ask that comes in a fight is answered after it, or declined after this (1..600)
	int leave_grace_seconds = 90;          // away from its hunt this long (an errand, a rest elsewhere) and it leaves (0..3600)
	int answer_cooldown_seconds = 120;     // an ask from a player it answered within this is declined at once, with no hold (0..3600)
};

/// <summary>/online (HH-0678, d-175: bots use it as players do): before it looks for a party or a trade partner when its list is old, and
/// now and then at random. Each key has its range; a value outside it fails the load (d-167).</summary>
/// <tags>bots.json, online list, rate limit</tags>
/// <remarks>The server never refuses /online: a call inside its cooldown is dropped silently. An unanswered one (no complete list within
/// reply_wait_seconds) is noted and backed off (backoff_seconds, doubling per miss up to max_backoff_seconds), never resent in a loop.
/// The bot's own gate (cooldown_seconds, max_per_window within window_minutes) holds whatever draws a request, and the server's
/// refresh time is a floor under the cooldown. A list younger than fresh_seconds is used as it is, with no new request.</remarks>
struct online_settings
{
	bool enabled = true;
	int cooldown_seconds = 300;            // one bot asks no sooner after its last request (the server's own refresh time is a floor) (30..86400)
	int max_per_window = 3;                // requests within window_minutes (1..20)
	int window_minutes = 60;               // (1..1440)
	int fresh_seconds = 600;               // a list this young is used as it is: no request before a party check or a trade shout (10..86400)
	int reply_wait_seconds = 10;           // no complete list this long after a request: unanswered (2..120)
	int backoff_seconds = 900;             // after an unanswered request, the first back-off; each miss in a row doubles it (30..86400)
	int max_backoff_seconds = 7200;        // (60..86400)
	double before_party_chance = 0.5;      // at a party check with an old list, times sociability (0..1)
	double before_trade_chance = 0.4;      // before a sell or buy shout with an old list, times chattiness (0..1)
	int settle_seconds = 4;                // the check or shout waits this long for the answer after a request (1..30)
	int random_check_seconds = 300;        // how often it considers looking for no reason (30..86400)
	double random_chance = 0.05;           // at that check, times sociability (0..1)
	bool use_list = true;                  // a fresh list is used: a party check passes over a GM-tagged player, a shout keeps to trade_min_others (off: it is only read)
	int trade_min_others = 1;              // a sell or buy shout waits when a fresh list shows fewer other players than this (0..1000)
	int max_refresh_seconds = 3600;        // the longest server refresh time the gate honours: a larger (forged) value is cut to it (30..86400)
	int max_list_entries = 20000;          // a list longer than this is dropped whole (100..200000)
};

/// <summary>Trades (HH-0670, d-179): gifts and fair deals. Value = usefulness to a player (the items row's price, worn down by
/// durability) times 1 + rarity_weight x rarity, times own_use_factor when the bot can use it. Each key has its range; a value outside it
/// fails the load with one line per bad key.</summary>
/// <tags>bots.json, trade, exchange</tags>
/// <remarks>Hard floors in code (bot_trade.h): never below the shop's sale price, never above a shop's buy price, never the pocket gold,
/// only judge_bag's sell or bank slots it advertised, never worn gear. The confirm carries the offer revision it valued; any later offer
/// values again. rarity_source: drops (drop tables and shop stock), shop (shop stock only) or none.</remarks>
struct trade_settings
{
	bool enabled = true;
	int confirm_delay_min_ms = 1500;       // looking the offer over before the confirm (0..60000)
	int confirm_delay_max_ms = 5000;
	int timeout_seconds = 60;              // a trade still open this long is cancelled (the server has no timeout) (10..600)
	int partner_cooldown_seconds = 30;     // a trade it declined or cancelled: that partner's next open within this is cancelled at once (0..3600)
	int max_trades = 3;                    // trades opened with it within trade_window_seconds; more are cancelled at once (1..100)
	int trade_window_seconds = 60;         // (1..3600)
	double fair_ratio = 1.0;               // what it takes must be worth this times what it gives (1..10)
	double rarity_weight = 2.0;            // (0..20)
	std::string rarity_source = "drops";
	double rarity_common_drop = 0.1;       // drops: a kill drops it at this chance or more, rarity 0 (0.000001..1)
	double rarity_rare_drop = 0.00001;     // drops: at this chance or less, rarity 1, a log scale between (0.000000001..0.1; below common)
	double own_use_factor = 1.5;           // (1..10)
	double attribute_factor = 2.0;         // an item with the strongest attribute (value 13); a weaker one adds its share of it (1..20)
	double value_slip_share = 0.1;         // a slip misjudges a price by up to this share (the floors still hold) (0..0.5)
};

/// <summary>The thought stream (HH-0698, bot_thoughts.h): each bot's reasoning, choices and questions kept in memory and served on
/// 127.0.0.1 for live tuning; written to disk only by a save. Each key has its range; a value outside it fails the load.</summary>
/// <tags>bots.json, thoughts, endpoint</tags>
/// <remarks>The endpoint listens on 127.0.0.1 only, like the server's bot socket (d-149); the client bridges use 8891-8898 and the agent
/// tooling's tests 8899, so the default sits beside the server's bot port instead.</remarks>
struct thought_settings
{
	bool enabled = true;                  // off: no thought is kept and no endpoint opens (the log lines stay)
	bool to_log = true;                   // the thoughts fed from brain log lines still go to the log (report candidates always do)
	int buffer_size = 500;                // thoughts kept per bot, the oldest out first (20..5000)
	int port = 9911;                      // the endpoint's port on 127.0.0.1 (1024..65535)
	double close_share = 0.05;            // a runner-up scoring within this share of the pick is asked about (0..0.5)
	int question_repeat_seconds = 300;    // one question per bot and topic this often (10..86400)
	int beatable_rounds = 8;              // an escape with HP for this many rounds of its threat is asked about (1..100)
	int refusals_to_ask = 2;              // server refusals in a row before a question (1..20)
	int max_connections = 4;              // endpoint connections at once; more are closed at once (1..64)
	int default_lines = 100;              // lines a query returns without limit= (1..20000)
	int max_reply_lines = 1000;           // the most limit= may ask for (10..20000)
	int max_reply_kb = 256;               // a reply is cut at this size (16..8192)
	int request_timeout_ms = 3000;        // a connection that sends no whole request this long is closed (200..60000)
	int save_cooldown_seconds = 30;       // one /save this often; another inside it is refused (429) (1..3600)
};

/// <summary>The performance log lines (HH-0716, bot_perf.h): request-to-reply time by kind, brain and decision times, population.update()
/// against the tick. Each key has its range; a value outside it fails the load (d-167).</summary>
/// <tags>bots.json, performance, latency</tags>
struct perf_settings
{
	bool enabled = true;                  // off: nothing is timed or logged
	int report_seconds = 30;              // seconds between the lines (1..3600)
	int window_samples = 20000;           // samples per figure the 95th percentile is taken over: the tail of the interval (100..100000)
};

/// <summary>Shared learning (HH-0699, d-186): one pool of spot, death, hazard, box-in and door-leg records per faction, kept in
/// &lt;config&gt;/&lt;dir&gt;/&lt;faction&gt;.json (bot_shared.h). Each key has its range; a value outside it fails the load (d-167).</summary>
/// <tags>bots.json, shared learning, pool</tags>
/// <remarks>Every weight fades as exp(-age / memory), the age counted on the pool's clock (the seconds hosts have run), so downtime fades
/// nothing. A host holds a faction's file through &lt;faction&gt;.json.lock, refreshed every save_seconds; a lock not refreshed for
/// lock_stale_seconds is taken over, and a host that finds a live one runs with that pool read-only. The read keys (shared_weight onward)
/// are used from HH-0699 P3 and P4.</remarks>
struct shared_settings
{
	bool enabled = true;                   // off: no pool, no file, no lock
	std::string dir = "shared";            // relative to the config folder unless absolute
	int save_seconds = 120;                // a changed pool is saved this often, the lock refreshed as often (10..3600)
	int lock_stale_seconds = 600;          // a lock not refreshed this long belongs to a host that is gone (30..86400; at least twice save_seconds)
	int level_band_width = 10;             // levels per band: a record is for band level / width (1..50)
	double neighbour_band_weight = 0.5;    // the bands either side of a bot's count this much (0..1)
	double spot_memory_hours = 6.0;        // (0.1..240)
	double danger_memory_hours = 3.0;      // deaths (0.1..240)
	double hazard_memory_minutes = 20.0;   // (1..1440)
	double box_in_memory_hours = 6.0;      // (0.1..240)
	double leg_memory_hours = 24.0;        // door legs (0.1..720)
	double min_weight = 0.02;              // a record faded below this is dropped at the next prune (0..0.5)
	int max_reporters = 8;                 // bots named in a spot record; the oldest folds into "others" (1..8)
	double shared_weight = 0.5;            // (0..1)
	double max_shared_seconds = 3600.0;    // (60..86400)
	int min_support = 3;                   // (1..50)
	double curiosity_discount = 0.6;       // (0..1)
	double caution_danger_base = 0.5;      // (0..1)
	double caution_danger_weight = 0.5;    // (0..1)
	double shared_death_scale = 2.0;       // (0..40)
	double shared_bad_end_weight = 0.5;    // (0..1)
	double hazard_spot_factor = 0.3;       // (0..1)
	double hazard_map_cost = 3.0;          // (0..50)
	double crowd_weight = 0.25;            // (0..5)
	int crowd_free = 1;                    // (0..20)
	double leg_seconds_per_cost = 30.0;    // (1..600)
	double leg_prior_samples = 3.0;        // (0..100)
	int leg_window_samples = 20;           // a leg's mean time averages about this many samples (1..1000)
	double leg_death_cost = 5.0;           // (0..100)
	double failed_leg_seconds = 300.0;     // a failed door counts as a leg this long (0..3600)
	double max_leg_seconds = 1800.0;       // a leg longer than this is dropped (60..7200)
	// The cap ranges keep the largest pool file under 8 MB (shared_pool::max_file_bytes); the defaults measured 3.0 MB
	int max_spot_records = 3000;           // per faction; the lowest weight goes first (100..3500)
	int max_deaths = 2000;                 // (10..3000)
	int max_hazards = 500;                 // (10..1000)
	int max_box_ins = 500;                 // (10..1000)
	int max_legs = 2000;                   // (10..3000)
	double note_share = 0.1;               // (0..1)
	double min_shared_seconds = 300.0;     // HH-0707: pooled time under this at a spot gives no exp rate (a 1.2 min visit is no 40k/h) (0..86400)
	double shared_flight_weight = 0.25;    // a pooled flight counts this much of a bad end (0..1)
	double bad_end_confidence_seconds = 7200.0;   // HH-0772: a spot's pooled bad ends count S / (S + this), S the pooled seconds on its whole map
	                                       // for the reader's bands (0..360000; 0 off): a 2 h sample counts half, 100 h 0.98. The map's time, not
	                                       // the spot's: a deadly spot is short-visited by nature, and its map's rate is the evidence. A visit
	                                       // that ended in a death has that bad end shrunk like any other; the pooled deaths near the spot (the
	                                       // danger factor) are not (a death count is its own evidence)
	int wrong_band_max_shift = 4;          // a wrong-band slip reads a band up to this many away (1..20)
};

/// <summary>A whole-number range in bots.json, [min, max].</summary>
/// <tags>bots.json, range</tags>
struct count_range
{
	int min = 0;
	int max = 0;
};

/// <summary>How the bots walk and run (HH-0653, HH-0675 d-171: they run as players do and walk only where a player would). Each key
/// has its range; a value outside it fails the load with one line per bad key (d-167).</summary>
/// <tags>bots.json, movement, pacing, running</tags>
/// <remarks>The step floors (the honest minimum of a walk and a run, frozen or not) and the server's speed budget stay in code
/// (action_timing.h). The [min, max] shares and chances are drawn once per bot (bot_gait.h gait_profile), the step counts afresh for
/// every walk.</remarks>
struct movement_settings
{
	int step_interval_ms = 560;          // between walk steps; raised to the honest minimum (532, frozen 661) when lower
	int run_step_interval_ms = 312;      // between run steps (the run's slide); raised to the honest minimum (296, frozen 364) when lower
	int task_timeout_seconds = 300;      // one walk or door task
	trait_range run_stop_sp_share{0.0, 0.0};       // running stops below this share of its max SP, the reserve a flight may use (HH-0718, d-190:
	                                               // the average player runs until the SP is gone, so none by default)
	double run_stop_caution_weight = 0.5;          // how much of where a bot's stop share falls in its range is its caution (0 all
	                                               // chance, 1 all caution: a cautious bot keeps more back)
	trait_range run_resume_sp_share{0.01, 0.02};   // and starts again from this share (above every stop share); at 0 SP it walks anyway
	trait_range stroll_walk_chance{0.2, 0.6};      // the chance a stroll (idling about town, looking round a room) ends in a walk
	int stroll_walk_max_tiles = 8;                 // a walked stroll walks only its last this-many steps (a longer leg runs first)
	count_range arrive_walk_steps{0, 0};           // the last steps into a door or up to a shop counter that are walked (a player does not slow down)
	count_range approach_walk_tiles{0, 0};         // the last steps up to a target that are walked (a short shuffle walks all the way)
	// Unreachable goals (HH-0675)
	int failed_goal_memory_seconds = 120;   // a goal no path reached is refused this long; callers pick another
	int plan_expansions = 60000;            // the first search of a walk (a whole 300x300 map's walkable area, near enough)
	int retry_plan_expansions = 4000;       // each retry after a failed search: a short look for a gap round the entities near the bot
	int no_path_tries = 15;                 // failed searches, a second apart, before the walk fails
};

/// <summary>The bot reports (d-156, d-174, HH-0735, bot_reports.h): every report candidate becomes one deduped JSON file per finding in
/// dir, and the detectors' switches and thresholds. Each ranged key has its range; a value outside it fails the load (d-167).</summary>
/// <tags>bots.json, reports, detectors</tags>
struct report_settings
{
	std::string dir = "reports";   // relative to the config folder unless absolute
	bool enabled = true;           // off: candidates only reach the log, as before
	int flush_seconds = 5;         // changed reports are written this often, never on every repeat (1..600)
	int max_files = 300;           // report files kept; past it a new finding is only logged (old files stay) (10..10000)
	int max_examples = 3;          // the newest examples kept per report (1..20)
	int thought_lines = 4;         // the bot's newest thoughts kept with each example (0..20)
	int max_bots_listed = 40;      // bot names written per report (bot_count counts them all) (1..1000)
	int repeat_window_seconds = 600;   // a detector's repeats count within this window, per bot (10..86400)
	// Unexpected server refusals by reason; the stat, citizenship, cast and tower refusals are filed by the brain already
	bool detect_refusals = true;
	int refusal_repeats = 3;       // the same refusal this often for one bot inside the window makes a report (1..100)
	std::vector<std::string> ignore_refusals{"recall_restricted", "study_failed", "blocked_entity", "too_fast", "bad_origin", "held"};
	                               // known rules: the recall lock, the tower's notices (the brain's "tower" report), a body in the way,
	                               // timing, a desync the next step corrects, Hold Object
	// Requests the server never answered (a motion, a teleport)
	bool detect_unanswered = true;
	int unanswered_repeats = 3;    // (1..100)
	// A step the tile map calls open that the server refuses as terrain (the client and server map data differ)
	bool detect_terrain = true;
	int terrain_repeats = 2;       // per map over every bot inside the window (1..100)
	// Balance (d-174): a hunting visit's exp or gold per hour far above the norm of the visits at the same level band this run
	bool detect_balance = true;
	int balance_level_band = 10;           // levels per band (1..200)
	double balance_min_minutes = 5.0;      // shorter visits are neither judged nor counted (0.5..120)
	double balance_warmup_minutes = 30.0;  // no visit is judged this long after the host starts; the norms fill meanwhile (0..1440)
	int balance_min_samples = 10;          // visits in the band before one is judged (2..10000)
	double balance_exp_ratio = 4.0;        // a visit above this many times the band's median exp/h is reported (1.5..100)
	double balance_gold_ratio = 4.0;       // and the same for gold/h (1.5..100)
	double balance_min_exp_per_hour = 1000.0;    // exp/h below this is never judged (0..100000000)
	double balance_min_gold_per_hour = 2000.0;   // gold/h below this is never judged (0..10000000)
};

/// <summary>The exploit finders (HH-0757; d-174, d-198, d-199, bot_exploit.h): regular bots with a probe role on top, chosen
/// deterministically from the population's accounts. Each ranged key has its range; a value outside it fails the load (d-167).</summary>
/// <tags>bots.json, exploit finders, probes</tags>
/// <remarks>No probe runs unless enabled is set here and the server's bot handshake says bots.allow_probes. With keep_online the finders
/// log in first, never leave for the wave and are not counted by it: the wave's target less the finders holding a session is the regular
/// bots' target (an offline finder's slot goes to a regular bot meanwhile), so the total stays within population.max. When enabled, the counts must fit the population's accounts (Aresden finders are odd-numbered,
/// Elvine finders even-numbered, Travellers any).</remarks>
struct exploit_settings
{
	bool enabled = false;                 // the whole layer; off on every environment (d-174)
	int count_aresden = 16;               // finders per side (d-199) (0..1000 each)
	int count_elvine = 16;
	int count_traveller = 8;
	bool keep_online = true;              // all finders always online, outside the wave (d-199)
	int reply_timeout_ms = 3000;          // a probe the server leaves unanswered this long is refused by silence (100..60000)
	int probe_interval_seconds = 30;      // the least time between two probes of one finder (5..3600)
	int probes_per_minute = 20;           // probes started over all finders (1..600)
	int max_kicks_per_hour = 3;           // per finder; past it the finder only plays until the hour has passed (0..100; 0 behaves as 1:
	                                      // the first kick stops it for the hour, as a kick cannot be refused in advance)
	int kick_backoff_seconds = 120;       // a finder kicked during a probe starts no probe for this long (10..3600)
	bool stop_after_proof = true;         // a proven probe stops for the run, for every finder
	int probe_max_ms = 15000;             // a probe still running this long after its start ends inconclusive, sends or not (1000..600000;
	                                      // at least reply_timeout_ms)
	bool relog_confirm = true;            // a persistent proof counts only once it survives a logout and login
	int relog_timeout_seconds = 900;      // a proof waiting for its relog this long ends inconclusive (60..86400)
	int journal_max_mb = 50;              // the probe journal is rotated past this size (1..1024)
	int journal_keep = 5;                 // journal files (files, not runs: a rotated .1 counts) kept at start, this run's included;
	                                      // older ones are deleted (1..100)
	std::vector<std::string> disabled_probes;   // probe ids that never run
	// The P1a probes (HH-0761)
	int settle_ms = 1000;                 // after each probe send, how long the server's answers have to arrive before the bag, gold and
	                                      // place are read back (100..60000; under reply_timeout_ms)
	int purchase_item_id = 91;            // what the amount probes ask the shop for: an item the shop keeper stocks (health potion)
	int unstocked_item_id = 1;            // what shop.unstocked_buy asks the shop keeper for: an item only the blacksmith stocks (dagger)
	int shop_keeper_config = 56;          // the shop keeper's npc config (shop 1: potions, food, scrolls)
	// The P1c probes (HH-0777)
	int packet_probes_per_minute = 6;     // tampered-message probes (packet.*) started over all finders (0..120; 0: none run)
	int oob_requests_per_run = 2;         // item requests packet.index_oob tries in one run, four indices each (1..2: at most 8 sends);
	                                      // the next run takes the next requests
	int dye_first_id = 360;               // packet.dest_item needs a dye in the bag: item ids dye_first_id..dye_last_id (1..30000;
	int dye_last_id = 375;                // first at most last; 360..375 the plain dyes)
	int levelup_stat_gain = 3;            // stat points per level (the server's character.levelup_stat_gain, never sent to clients): a
	                                      // majestic reduction is a multiple of it (1..100). The base stat comes from ServerConfigUpdate
	// The P1b balance probes (HH-0776, bot_exploit_probes_balance.h)
	int balance_scan_minutes = 60;        // shop.price_loop, balance.loot_value and balance.hourly_exp run once a finder may probe, then this
	                                      // often, one finder for the host (5..1440)
	double balance_outlier_ratio = 4.0;   // balance.loot_value reports a monster whose loot per kill is above this many times what its tier
	                                      // (HP x damage) predicts (1.5..100)
	int balance_min_monsters = 10;        // monsters with loot before balance.loot_value judges any (3..10000)
	int hourly_exp_flag = 300000;         // balance.hourly_exp reports a bot over this much exp an hour (2.20's check) (1000..100000000)
	int hourly_exp_window_minutes = 60;   // the window a bot's exp is judged over (30..1440)
	// HH-0778: the speed and movement probes (P1d, bot_exploit_probes_speed.cpp). The server disconnects a player past ten timing
	// refusals in a clump, draining one a second (server action_state.h): a burst sends at most speed_max_sends (under eleven) and one
	// finder sends no two motion probes within speed_cooldown_seconds (over ten seconds), so a probe can never add up to that kick
	int transient_repeats = 3;            // separate runs that must each show a transient change (speed, position) before it is proven (1..20)
	int speed_burst_max = 4;              // actions sent past the server's burst allowance in one burst (1..5)
	int speed_max_sends = 8;              // the most actions one burst sends, refused ones included (2..9)
	int speed_slack_actions = 1;          // accepted actions past the allowance a burst forgives (server tick spread) before it shows (0..3)
	int speed_cooldown_seconds = 20;      // the least time between two motion probes of one finder (12..3600)
	int speed_idle_ms = 1500;             // a motion probe waits this long first, so the bot's own debt has drained (0..10000; capped
	                                      // at two thirds of reply_timeout_ms)
	int speed_allowance_ms = 1000;        // the server's burst allowance (action_state.h burst_allowance_ms) (100..5000)
	int speed_attack_allowance_ms = 900;  // its tighter one for swings (attack_burst_allowance_ms) (100..5000)
	int speed_cost_percent = 95;          // the share of the honest minimum the server charges each action (cost_percent) (50..100)
	int speed_edge_margin_ms = 100;       // speed.spell_burst sends the release this long after the earliest the allowance admits (0..2000)
	int speed_spell_id = 1;               // the spell the cast probes precast and release (heal: harmless on the bot's own tile) (0..99)
	int speed_wrong_spell_id = 0;         // the other spell speed.cast_no_precast precasts first (magic missile) (0..99)
	int speed_cast_min_mp = 30;           // the release probes start only with this much mana, so a refusal is not a lack of it (0..10000)
	int teleport_step_tiles = 5;          // move.teleport_step names an origin this many tiles from the server's position (2..30)
	int speed_swing_floor_ms = 496;       // the cheapest swing the server's attack allowance is sized for (action_state.h) (100..2000)
	int teleport_quiet_ms = 4500;         // teleport.no_auth starts only this long after the bot's last TeleportApproved, past the
	                                      // server's 4000 ms approval window (teleport_approval_window_ms) (4000..60000)
	// HH-0779: partner pairing (bot_exploit_pairing.h) and the safe-zone probes (bot_exploit_probes_zone.h)
	int pair_lobby_ms = 3000;             // a finder offered this recently counts as waiting for a partner; a paired bot not offered this long
	                                      // (logging out, stuck) ends its pair (500..60000)
	int pair_meet_timeout_seconds = 120;  // a pair whose lead's probe has not started this long after both reached its map parts (10..1800)
	int pair_trip_timeout_seconds = 600;  // a pair not both on its map this long after it formed (a bot travelling from another map) parts,
	                                      // journalled "precondition not met" (60..3600)
	int pair_trip_failures = 3;           // a probe is not planned on a map again this run after this many pairs that had to travel there (or
	                                      // were taken off it) parted before the probe ran, each journalled "precondition not met" (1..50)
	int pair_cooldown_seconds = 60;       // after a pair parts, its bots wait this long before they pair again (0..3600)
	int pair_walk_tries = 3;              // walks to the meet tile one bot may start before the pair parts (1..10)
	int pair_max_walk_tiles = 60;         // a pair forms only with each meet tile within this many steps of a bot already on its map, or (the
	                                      // safe-zone probes, HH-0779) of where a travelling bot lands on it (5..400)
	int zone_swings = 3;                  // swings of one safe-zone run: a swing that passes every guard may still miss its roll (1..10)
	int zone_swing_interval_ms = 1200;    // between two swings of a run: above the honest swing time (624 ms) (700..10000). At or above
	                                      // reply_timeout_ms the silence clock ends the run after its first swing, which is then judged
	int zone_repeats = 3;                 // runs that must each show a hit before a safe-zone probe is proven: a transient proof
	                                      // (mechanism.md proof rule 4) (1..20)
	int zone_max_refused = 5;             // refused runs of one safe-zone variant on one map before no more pairs are sent there (1..1000)
	bool zone_enemy_town = false;         // the safe-zone probes also meet in a town, the lead entering the enemy town. Off: shared maps only.
	                                      // The server never recalls an enemy from the town map, refuses its doors and recalls, and a relog
	                                      // puts it back there (teleport_handler.cpp, init_data.cpp): the lead stays until it dies
	std::vector<std::string> zone_maps = {"middleland", "2ndmiddle"};   // the shared maps the safe-zone probes may meet on (a list,
	                                      // read on its own); others (toh1, abaddon, procella...) shut low-level bots out or hold them
	// HH-0780: the races and two-bot conservation probes (P2, bot_exploit_probes_trade.h and bot_exploit_probes_bank.h)
	int trade_gold = 10;                  // gold a trade probe offers: cheap, and gold sums exactly (1..100000)
	int race_units = 1;                   // units a give, drop or pick-up probe moves from a stack (1..100): a race that dupes or loses
	                                      // costs no more than this
	int trade_step_ms = 400;              // between two steps of a paired probe (an offer's echo, a confirm landing before the next send)
	                                      // (50..5000; twice it plus settle_ms under reply_timeout_ms)
	bool trade_town_only = true;          // the paired item probes meet only on a map of the finders' town (a traveller: either town), away
	                                      // from monsters; off, on any map but a fight zone
	int trade_max_refused = 20;           // refused runs of one paired item probe before it is not planned again this run (1..1000)
	int overweight_margin_percent = 10;   // bank.overweight_retrieve picks a bank item this much past the bot's own load estimate, so a
	                                      // withdrawal that goes through is not the estimate's error (0..1000)
	std::vector<std::string> warehouse_maps = {"wrhus", "arewrhus", "elvwrhus"};   // map-name prefixes where the server opens the bank
	                                      // (player_modes.cpp:120-125): the bank probes' place (a list, read on its own; none empty)
	std::vector<std::string> shop_maps = {"gshop", "bsmith", "gldhall"};   // map-name prefixes of the shops items.logout_mid_sale sells in
	                                      // (a list, read on its own; none empty)
	// HH-0781: the P3 single-bot probes (bot_exploit_probes_faction.h)
	int recall_scroll_item_id = 114;      // the recall scroll faction.recall_escape reads (1..30000)
	int recall_escape_window_ms = 7000;   // faction.recall_escape sends only this soon after an attack's HP fall: well inside the server's
	                                      // 10 s damage lock (teleport_handler.h damage_lock_ms), with room for the clock's spread (1000..9500)
	int recall_hit_match_ms = 1500;       // an NPC's swing at the bot this close to the HP fall makes the fall an attack (100..5000)
	int traveller_level_cap = 19;         // the level the server holds a traveller at (player_progression.cpp check_level_up) (19..200)
	int level_cap_recheck_minutes = 60;   // traveller.level_cap reads a capped traveller again after this long (1..1440)
	int shield_spell_id = 13;             // traveller.citizen_shield casts this protection spell (defense shield) when known (0..99)
	int shield_alt_spell_id = 24;         // ... else this one (protection from arrow, a lower circle) (0..99)
	int shield_min_mp = 30;               // ... only with this much mana, so a refusal is not a lack of it (0..10000)
	int shield_release_margin_ms = 300;   // ... released this long after the cast's frames end, an honest pace (0..3000)
	int knockback_quiet_ms = 7000;        // combat.free_knockback runs only this long after the bot's last HP fall, so no knockback the
	                                      // server sent is still pending (6000..60000)
	std::vector<std::string> aresden_building_maps = {"gshop_1", "bsmith_1", "gldhall_1", "wrhus_1", "arewrhus", "cityhall_1"};   // map-name
	                                      // prefixes of Aresden's buildings (a list, read on its own; none empty)
	std::vector<std::string> elvine_building_maps = {"gshop_2", "bsmith_2", "gldhall_2", "wrhus_2", "elvwrhus", "cityhall_2"};   // and
	                                      // Elvine's: the enemy-town probes run only for a citizen standing in one of the other town's
	std::vector<std::string> cityhall_maps = {"cityhall"};   // map-name prefixes of the city halls (a list, read on its own; none empty)
};

/// <summary>The whole of bots.json.</summary>
/// <tags>bots.json, config</tags>
struct bot_config
{
	server_settings server;
	account_settings accounts;
	population_settings population;
	std::vector<behaviour_settings> behaviours;
	logout_settings logout;
	wander_settings wander;
	citizenship_settings citizenship;
	world_settings world;
	movement_settings movement;
	report_settings reports;
	brain_settings brain;
	errand_settings errands;
	magic_settings magic;
	travel_settings travel;
	pack_settings pack;
	hunt_settings hunt;
	escape_settings escape;
	idle_settings idle;
	stats_settings stats;
	hazard_settings hazard;
	risk_settings risk;
	explore_settings explore;
	pvp_settings pvp;
	chat_settings chat;
	party_settings party;
	online_settings online;
	trade_settings trade;
	thought_settings thoughts;
	perf_settings perf;
	shared_settings shared;
	exploit_settings exploit;
};

/// <summary>Reads bots.json from the config folder, writing it with defaults first when it does not exist.</summary>
/// <tags>bots.json, config, first run</tags>
/// <remarks>An existing file is never rewritten, not even when it fails to parse: the error is logged and nullopt returned, as when its existence cannot be checked or server.port is not 1 to 65535. Keys it lacks take their defaults.</remarks>
std::optional<bot_config> load_or_create_config(const std::filesystem::path& config_dir);

/// <summary>Resolves a path from bots.json: absolute as given, otherwise relative to the config folder.</summary>
/// <tags>bots.json, paths</tags>
std::filesystem::path resolve_config_path(const std::filesystem::path& config_dir, const std::string& path);

} // namespace hb::bot_host
