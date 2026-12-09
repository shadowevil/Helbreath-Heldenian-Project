// bot_brain.h: one bot's brain (HH-0655, B1 skeleton): its knowledge and personality, what it decides to do next, and its brain file
// kept up to date while it plays.

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_errands.h"
#include "bot_explore.h"
#include "bot_intelligence.h"
#include "bot_knowledge.h"
#include "bot_magic.h"
#include "bot_planner.h"
#include "bot_shared.h"
#include "bot_social.h"
#include "bot_spots.h"
#include "bot_survival.h"
#include "bot_threat.h"
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>

namespace hb::bot_host
{

class bot_session;
class bot_task;
class game_data;
class invite_board;
struct seen_entity;
struct task_context;

/// <summary>What the bot's hunts came to this session, for the progress CSV and the logs.</summary>
/// <tags>brain, hunt, statistics</tags>
struct hunt_counters
{
	int kills = 0;
	int items = 0;            // items picked up from its own kills
	int courtesy_skips = 0;   // monsters left because a player had them
	int items_left = 0;       // own drops judge_item left on the ground
	int escapes = 0;          // fights it ran from (HH-0666)
	int rests = 0;            // rests begun (between fights, after an escape, before a logout)
	int recalls = 0;          // recalls that took it away
	int errands = 0;          // town errands finished (HH-0667)
	int errands_failed = 0;
	std::int64_t sold_gold = 0;     // what its errands sold, spent and banked (deposits less withdrawals) this session
	std::int64_t spent_gold = 0;
	std::int64_t banked_gold = 0;
	int casts_landed = 0;     // releases whose MP fell (HH-0668)
	int casts_fizzled = 0;    // releases that failed the cast roll (magic_failed)
	int casts_unpaid = 0;     // releases with no MP fall and no fizzle: refused
	int casts_interrupted = 0;
	int casts_refused = 0;    // precasts refused or unanswered
	int spells_learned = 0;
	int idles = 0;            // rests and mana waits that lasted idle.log_seconds or more (HH-0728)
	int idle_seconds = 0;     // their total
};

/// <summary>A bot's brain: lives as long as the run, across its sessions; the scheduler asks it for the next task.</summary>
/// <tags>brain, planner, knowledge</tags>
/// <remarks>Goals: hunt (B7, HH-0669: at the spot rank_spots and pick_spot choose from the whole catalogue, bot_spots.h), wander (now and then, more for a
/// sociable bot, never twice running), civil right (B3: join the home town at level 5, make_civil_right) and logout (when the scheduler
/// sends the bot home). B4 (HH-0666): a rest when hurt, an escape (flee, recall, rest) that replaces any task when losing a fight
/// (wants_escape), potions and food beside the tasks (update_survival), and deaths kept in the brain file that weigh against spots and
/// kinds (spot_death_factors). Stat points are spent beside the tasks (update_stats). Each choice is one line on the brain log
/// when brain.decision_log is set. The brain file is read at login, written once the character is known (its build may have been
/// inferred), every save_interval while online, and at logout. The build comes from the file, else from an existing character's
/// stats, else from the personality.</remarks>
class bot_brain
{
public:
	static constexpr bot_time save_interval_ms = 5 * 60 * 1000;
	static constexpr bot_time no_spot_warning_ms = 10 * 60 * 1000;

	bot_brain(std::string account, int account_number, const bot_config& config, const game_data& data, std::filesystem::path knowledge_dir);

	/// <summary>Before a login: reads the brain file (a fresh start when it is missing or corrupt) and counts a session.</summary>
	void on_login();
	/// <summary>Every tick while the session is in the game: the first time the character is known, settles the build and logs the
	/// character; then saves the brain file when it is due.</summary>
	void update(const bot_session& session, bot_time now);
	/// <summary>When the session ended (logged out or failed): logs the character and writes the brain file.</summary>
	void on_logout(const bot_session& session, bot_time now);
	/// <summary>Whether this session's character is known yet (its first update after the init data).</summary>
	bool character_known() const { return m_character_known; }

	/// <summary>A Traveller exploit finder (HH-0757) stays a traveller: it never asks a city hall for citizenship.</summary>
	void set_stays_traveller(bool stays) { m_stays_traveller = stays; }
	bool stays_traveller() const { return m_stays_traveller; }
	/// <summary>Whether a LevelUpSettings it sent still waits for its answer (an exploit probe starts none meanwhile, HH-0777).</summary>
	bool stat_request_out() const { return m_stat_request.has_value(); }

	/// <summary>The next task, logged as a decision: a rest first when hurt (before a logout also when poisoned, once a leave), then logout
	/// when leaving, else a hunt (or now and then a wander).</summary>
	std::unique_ptr<bot_task> next_task(task_context& context, bool leaving);

	/// <summary>A kill of its own: counted, and folded into what it knows of the monster (a kill by spell teaches the hits taken only).</summary>
	void note_kill(int config_id, int swings, int damage_taken, int hits_taken, bool by_spell = false);
	/// <summary>Whether to fight by spell now (HH-0668): a caster (is_caster) not backing off after max_failed_casts unpaid releases in a
	/// row, in casting_mode's hysteresis on its MP (its mana potions count only below the share survival_guard drinks at). A change of mode
	/// is logged. A slip at the change back to casting (HH-0687, HH-0688) keeps it on its weapon magic.melee_linger_seconds more.</summary>
	bool casting(const bot_session& session, bot_time now);
	/// <summary>Whether a caster is out of mana now (HH-0687): casting_mode says its weapon (no MP and no mana potion it would drink), not a
	/// back-off from refused casts nor a slip's linger. A hunt waits for its MP between fights then (magic.wait_for_mana).</summary>
	bool out_of_mana(const bot_session& session, bot_time now);
	/// <summary>What a cast came to: counted; max_failed_casts unpaid (refused) releases in a row back casting off for
	/// cast_backoff_seconds (logged as a report candidate). A fizzle is the cast chance at work: counted, never a refusal.</summary>
	void note_cast(cast_outcome outcome, bot_time now);
	/// <summary>The share of its recent answered casts (the last magic.interrupt_window_casts) that a hit cut off, with the prior
	/// (interrupt_share, HH-0739): what a precast backs off by and the kill-time estimate counts.</summary>
	double cast_interrupt_share() const;
	/// <summary>The spell to buy at the tower on an errand: next_spell_to_learn, affordable from its carried and banked gold past what its
	/// supplies would cost (can_afford_spell; the errand pays the supplies first), a tower in its town, no refusal within
	/// magic.study_backoff_minutes. nullopt otherwise.</summary>
	std::optional<int> spell_to_learn(const bot_session& session, std::string_view home_town) const;
	/// <summary>A tower purchase answered: learned (counted, logged) or refused (no other for magic.study_backoff_minutes).</summary>
	void note_spell_study(bool learned, int magic_id, bot_time now);
	void note_items(int picked_up, int left);
	void note_courtesy() { ++m_counters.courtesy_skips; }
	const hunt_counters& counters() const { return m_counters; }
	/// <summary>This bot's cast trace (HH-0763): its attack casts followed from the release, kept across hunts so the summary is per bot.</summary>
	cast_tracker& cast_trace() { return m_cast_trace; }
	/// <summary>The short wander a bot does after a fault dropped its task (HH-0663 isolation), logged as a decision.</summary>
	std::unique_ptr<bot_task> recovery_task(task_context& context, bot_time duration_ms);

	/// <summary>Every tick in the game (HH-0665): spends level-up points by the stat plan, a batch at a time, the way a player opens the
	/// stat window after a level-up or a login; then follows the request until the stats show it, a refusal or a timeout.</summary>
	/// <remarks>
	/// - When: a batch is due stats.spend_after_level_up_*_ms after a level-up, spend_after_login_*_ms when it finds points waiting (a login, the
	///   older bots' backlog), spend_between_batches_*_ms after a batch the pool outlasted; each stretched by the pause trait. Due while it
	///   fights (fighting) or was hit in the last stats.quiet_after_hit_ms, it waits, but never past
	///   stats.spend_grace_seconds from when the points were first unspent (HH-0733; stat_spend_due), the grace overriding the pacing too.
	///   Nothing is planned or sent while it is dead or not in the game; the grace clock runs on and it spends when it is back.
	/// - What: batch_points of the pool, allocate_points by the plan, within the server's max_stat_value; one LevelUpSettings.
	/// - The answer: taken when the stats equal the stats before plus the batch (SettingSuccess alone is not proof: angelic pendants send
	///   it too, item_manager.cpp); refused on SettingFailed or no change within stats.stat_answer_timeout_ms, then it asks again after stats.refusal_retry_seconds,
	///   re-planned from the server's pool, without end; after stats.refusal_slow_after refusals in a session the wait is
	///   stats.refusal_slow_seconds (each slowed try a warn line), and only those first refusals are report candidates. A pool no stat can
	///   take (all at cap) stops it until the pool grows or is spent.
	/// </remarks>
	void update_stats(bot_session& session, bool fighting, bot_time now);
	/// <summary>A citizenship request refused or unanswered (civil_right_task): counted in the brain file, logged as a report candidate,
	/// and no new request before a back-off of citizenship_backoff_s doubling with each refusal in a row (at most a day).</summary>
	void note_citizenship_refused(const task_context& context, std::string_view why);
	/// <summary>A city hall trip that could not be made: no new one this session for trip_backoff_ms.</summary>
	void note_citizenship_trip_failed(std::string_view why);

	/// <summary>Every tick in the game while alive (HH-0666): potions, food and the cure by survival_guard, beside the task. First it reads
	/// the damage coming in (HH-0702, burst_read_of and burst_damage), which the potions and wants_escape weigh this tick; as a burst starts
	/// a slip (d-182) may misread it, once for the burst (escape_settings).</summary>
	void update_survival(bot_session& session, bool fighting, bot_time now);
	/// <summary>Every tick in the game while alive (HH-0687): a caster's hands, once every magic.loadout_check_ms, the one owner of them
	/// beside spell_caster::free_hands (which frees them at a cast). caster_hands decides: its wand or empty hands, a melee weapon only in a
	/// fight while it does not cast (casting), put away outside a fight once it casts again, never between fights before (a release
	/// waits for its ItemReleased, unmarked after magic.hands_answer_ms); in a fight the cast frees the hands. Each equip and release is logged.</summary>
	void update_loadout(bot_session& session, bool fighting, bot_time now);
	/// <summary>Every tick in the game while alive (HH-0695), at most every hazard_refresh_ms: the danger zones of the hostile units in view
	/// (hostile_unit, hazard_reach, closing_in), each read once while it stays in view (judged_radius: a slip reads it short), given to the
	/// navigator (navigator::set_hazards). A unit newly seen is logged on debug. Every monster in view feeds the threat memory (HH-0788),
	/// through update_threats, and the view is a look for the place beliefs (HH-0792).</summary>
	void update_hazards(bot_session& session, bot_time now);
	/// <summary>Whether the bot, rested, would not fight the kind config_id (refuses_as_judged with its HP full): the kinds whose spawn
	/// areas the route dangers round (HH-0773). Cached per kind, judged afresh every travel.route_shun_refresh_ms; nothing is refused
	/// before the character is known.</summary>
	bool refuses_rested(const bot_session& session, int config_id, bot_time now);
	/// <summary>One refresh of the threat memory (HH-0788, from update_hazards): every monster in view on map fed to it, each kind judged
	/// by judge_kind (lethal: refuses_rested, or it out-hits or out-casts the bot rested, the prey gate applied; gated when only the gate's
	/// hit rule makes it lethal); nothing is lethal before the character is known.</summary>
	void update_threats(const bot_character& character, bot_time cast_frames_ms, const world_view& view, std::string_view map, bot_time now);
	/// <summary>The threat memory (HH-0788): the brain's, so it outlives the hunt, the escape and the map.</summary>
	const threat_memory& threats() const { return m_threats; }
	threat_memory& threats() { return m_threats; }
	/// <summary>The place beliefs (HH-0792): what it believes is about each place now, from its looks; the brain's, so they outlive hunts.</summary>
	const place_beliefs& places() const { return m_places; }
	/// <summary>What it expects about spot now (HH-0792): its beliefs over the spot and hunt.crowd_radius_tiles round it, over the spot's
	/// prior (spot_prior, its lethal kinds judged by judge_kind).</summary>
	place_expectation expect_spot(const bot_session& session, const hunting_spot& spot, bot_time now);
	/// <summary>What its view shows now of spot and hunt.crowd_radius_tiles round it (present_in).</summary>
	place_present present_at_spot(const bot_session& session, const hunting_spot& spot, bot_time now);
	/// <summary>The players it expects about spot (hunt.crowd_radius_tiles of it) now, from its looks alone: the spot's crowd (HH-0740).</summary>
	double expected_players(const hunting_spot& spot, bot_time now) const;
	/// <summary>A hunt left spot for the crowd it found (HH-0792): it is not chosen again for explore.crowd_cool_off_seconds.</summary>
	void note_crowd_leave(const hunting_spot& spot, bot_time now);
	/// <summary>Whether a task other than a hunt, a defence, an escape, a fight, a logout or a citizenship request should be dropped for a
	/// defence that walks out of a hostile unit's zone (HH-0695): a zone presses it (pressing_hazard), at most once every
	/// hazard.step_aside_cooldown_ms. Logged when it says yes.</summary>
	bool hazard_step_aside(const bot_session& session, const bot_task& task, bot_time now);
	/// <summary>Every tick in the game while alive (HH-0670): chat, party and trade beside the task (bot_social). spot is the hunting
	/// spot's key while it hunts there, empty otherwise.</summary>
	void update_social(bot_session& session, const chat_book& book, std::string_view spot, bool fighting, bool leaving, bot_time now,
		invite_board& invites);
	/// <summary>An escape began: an open trade is cancelled and an unanswered party ask withdrawn.</summary>
	void social_escape(bot_session& session, const chat_book& book, bot_time now);
	/// <summary>Whether a player's trade or party request holds it still: a hunt starts no new fight (HH-0670).</summary>
	bool social_hold(bot_time now) const { return m_social.holding(now); }
	/// <summary>Sets a caster's hands at the next tick rather than at the next check (a fight that just ran out of mana).</summary>
	void hands_now() { m_next_loadout_ms = 0; }
	/// <summary>Fights with its weapon until until_ms, its hands set at the next tick (HH-0763: casts cut off with the steps back spent);
	/// casting() is false till then, as after unpaid casts.</summary>
	void weapon_until(bot_time until_ms)
	{
		if (until_ms > m_cast_backoff_until_ms) m_cast_backoff_until_ms = until_ms;
		hands_now();
	}
	/// <summary>The cast gear item ids the server refused to equip (HH-0687): collected by update_loadout from the session's refusals and
	/// kept for the run, across errands and sessions, so an errand never buys one again (cast_gear_offers).</summary>
	const std::vector<int>& refused_cast_gear() const { return m_refused_gear; }
	/// <summary>Whether to drop the task and run (should_escape): not while dead, while a health potion's answer is out, or when
	/// may_escape_again says no (the cooldown; an escape that has not got away and rested). Attacked means a monster next to it swung
	/// just now or any NPC hit it within escape.attacker_memory_ms from any range (under_attack), or its HP fell within attacked_window_ms while
	/// not poisoned. Attacked, a hunt's ask (ask_escape) is a yes.</summary>
	bool wants_escape(const bot_session& session, const bot_task& task, bot_time now) const;
	/// <summary>The escape task (flee, recall, rest), logged as a decision and counted. One a hunt asked for (ask_escape) thinks why and
	/// clears the ask.</summary>
	std::unique_ptr<bot_task> escape_task(task_context& context);
	/// <summary>Hits by monsters a hunt or a defence will not fight (HH-0703, note_unbeatable_hit): kept here, as each hit_answer builds
	/// a new defence.</summary>
	unbeatable_hits& unbeatable() { return m_unbeatable; }
	/// <summary>A hunt asks for an escape from a monster hitting it that it cannot beat (HH-0703): wants_escape says yes while something
	/// attacks it, for escape.attacker_memory_ms from now (an ask the cooldown holds lapses rather than fire with nothing hitting it). why is
	/// the escape's reason and thought. route_spot: the spot a hunt was on its way to with no visit open; the escape, when it runs, books it
	/// as fled (book_route_flee), so the next choice does not send the bot the same way again.</summary>
	void ask_escape(bot_time now, std::string why, std::optional<hunting_spot> route_spot = std::nullopt);
	/// <summary>A spot the bot was driven off the way to (HH-0703 review): folded into its record as a visit of travel.unreachable_seconds
	/// with nothing and a bad end (learn_visit), and the brain file saved. Unlike note_spot_visit it leaves the last good spot and the last
	/// closed visit alone: no visit was open. With travel.route_flee_books_map (HH-0773) every spot of catalogue on the same map is booked
	/// so, as they lie behind the same way; the faction pool hears of the one spot only.</summary>
	void book_route_flee(const hunting_spot& spot, const std::vector<hunting_spot>& catalogue);
	/// <summary>Whether a hunt's ask (ask_escape) still stands at now.</summary>
	bool escape_asked(bot_time now) const { return m_escape_asked_until_ms && !reached(now, *m_escape_asked_until_ms); }
	/// <summary>Every tick in the game after wants_escape (HH-0672, d-168): a task to take over from task, or nullptr. Notes players'
	/// attacks in their grudges (every attack_check_ms); answers a player hitting it (answer_attack) unless it fights or runs already; else,
	/// every pvp.scan_ms at a safe point, may start a fight or leave a hunt for a grudge (start_fight). bots names the host's own bots.</summary>
	std::unique_ptr<bot_task> pvp_step(task_context& context, bot_task& task, bool leaving, const invite_board& bots, bot_time now);
	/// <summary>A fight with a player ended (pvp_task): no new fight for pvp.fight_cooldown_seconds, none with that player for
	/// target_cooldown_seconds; a win goes into its grudge, and the brain file is saved.</summary>
	void note_pvp_end(std::string_view name, bool won, bot_time now);
	/// <summary>The grudge weight of a player now (0 for one it does not remember).</summary>
	double grudge_of(std::string_view name) const;
	survival_guard& survival() { return m_survival; }
	void note_recall() { ++m_counters.recalls; }
	void note_rest() { ++m_counters.rests; }
	/// <summary>A rest hit escape.rest_max_seconds (HH-0728): no rest starts for escape.rest_pause_seconds, so the planner restocks or hunts on.</summary>
	void note_rest_capped(bot_time now) { m_rest_pause_until_ms = now + static_cast<bot_time>(m_config.escape.rest_pause_seconds) * 1000; }
	/// <summary>An idle stretch of kind (rest, mana) that ran from since to now (HH-0728, d-193): when it lasted idle.log_seconds or more it
	/// logs one "idle kind seconds s at map (x,y)" line and counts in the idle counters; true when it did.</summary>
	bool note_idle(const bot_session& session, std::string_view kind, bot_time since, bot_time now);
	/// <summary>Whether an urgent errand is due (HH-0667: the bag full, the weapon broken with no spare, starving), checked once every
	/// errands.urgent_check_seconds: a hunt is asked to stop for it between fights. Never for a bot with no errand town.</summary>
	bool errand_urgent(const bot_session& session, std::string_view home_town, bot_time now);
	/// <summary>How a hurt bot out of a fight heals now (HH-0727, heal_way_for): the doors to its town's general shop by find_map_route,
	/// whether it can pay for a potion and no errand failed within errands.failure_backoff_minutes. Unless any_distance, a shop whose first
	/// door is farther than escape.rest_shop_tiles from the bot is no shop near (HH-0728: out in the middle of nowhere it may rest).</summary>
	heal_way heal_way_now(const bot_session& session, std::string_view home_town, bot_time now, bool any_distance = false) const;
	/// <summary>An errand ended (errand_task): its totals counted this session and in the brain file, which is saved; a failure backs
	/// off errands for errands.failure_backoff_minutes. One that ends still out of supplies counts towards errands.supplies_short_limit
	/// (HH-0769).</summary>
	void note_errand(bool ok, const errand_totals& totals, const bot_session& session, bot_time now);
	/// <summary>The survival view of the character now: mage by build, the threat round it (threat_round), this tick's burst damage.</summary>
	survival_view view_of(const bot_session& session, bool fighting) const;
	/// <summary>The thresholds its caution sets.</summary>
	survival_thresholds thresholds() const { return survival_thresholds_for(m_knowledge.traits().caution, m_config.escape); }
	/// <summary>Its wits (HH-0688): its intelligence on the one mistake curve every behaviour rolls.</summary>
	wits mind() const { return {m_knowledge.traits().intelligence, m_config.brain.intelligence}; }

	static constexpr std::int64_t citizenship_backoff_s = 10 * 60;
	static constexpr std::int64_t citizenship_backoff_max_s = 24 * 60 * 60;
	static constexpr bot_time trip_backoff_ms = 10 * 60 * 1000;
	static constexpr int traveller_soon_level = 15;   // from here a traveller goes to join at its next choice (exp stops at 19)
	static constexpr bot_time attacked_window_ms = 1500;
	static constexpr bot_time attack_check_ms = 250;     // players' attacks are looked for this often (HH-0672)
	static constexpr bot_time answer_retry_ms = 500;     // an attack it could neither answer nor run from is weighed again this much later
	static constexpr bot_time hazard_refresh_ms = 200;   // the hostile units' zones are read this often (an NPC steps every 600 ms or more)

	/// <summary>A hunt's time at its spot ended (HH-0669): the visit is folded into the brain file's record of the spot (bot_spots.h
	/// learn_visit) and the file saved. went_well: it found prey and lived (the next choice favours the spot, last_spot_bonus); bad_end:
	/// it died (1) or fled at a cost (travel.bad_end_flight_share) there (bad_end_amount, bad_end_weight).</summary>
	void note_spot_visit(const hunting_spot& spot, double seconds, double exp, int kills, int deaths, int potions, bool went_well, double bad_end);
	/// <summary>A ring closed (or nearly) round it at tile with no visit open (a defence, HH-0697): on the map of the last closed visit
	/// that counted no bad end, within travel.bad_end_seconds of its close and travel.spot_reach_tiles of the spot (tiles_from_spot), that
	/// spot counts one now (charge_bad_end) and loses the last-spot bonus; else nothing.</summary>
	void note_box_in(std::string_view map, tile_pos tile);
	/// <summary>A visit ended by running from a fight (an escape's flight): a flight on the spot's pool record (HH-0699).</summary>
	void note_flight(const hunting_spot& spot) { m_shared.flight(spot.key()); }
	/// <summary>A ring closed round it at tile while hunting spot_key (an open visit: the visit's close counts the bad end): the pool's
	/// box-in record (HH-0699).</summary>
	void share_box_in(std::string_view map, tile_pos tile, const std::string& spot_key);
	/// <summary>The bot's feed into its faction's pool (HH-0699); route_walker::update reports its legs to it.</summary>
	shared_reporter& shared() { return m_shared; }
	/// <summary>Where the faction pools are (bot_population, when shared.enabled) and the town the bot lives from before it is a citizen.
	/// The bot reports to the pool of its side, else of that town, once its character is known.</summary>
	void attach_shared(shared_store* store, std::string home_town);
	/// <summary>A hunt opened a visit at its spot: a death from now is that visit's, not the last closed one's.</summary>
	void note_visit_open(const hunting_spot& spot)
	{
		m_visit_open = true;
		m_shared.occupy(spot.key());   // again: a death or a door since the pick let the bot go
	}
	/// <summary>A William trip ended: on a failure no other for travel.william_backoff_minutes (logged as a report candidate).</summary>
	void note_william(bool ok, std::string_view dest, std::string_view why);
	/// <summary>Whether a hunt could recall out of a deep map: a recall scroll held (the spell is the escape task's, not counted).</summary>
	bool can_recall(const bot_session& session) const;
	/// <summary>The door ask names (escape_door_from) with the bot's map out-hit limit as too_dangerous (map_too_dangerous, HH-0783):
	/// its fighter rested, its caution, prey gate, deaths and learned monsters. The escape's door run and the hunt's exit plan (HH-0791)
	/// both ask here.</summary>
	std::optional<escape_door> refuge_door(const task_context& context, escape_door_ask ask) const;
	/// <summary>A hunt left map for a lethal mark closing (HH-0791): no spot on it is chosen for risk.exit_cool_off_seconds.</summary>
	void note_exit_cool_off(std::string_view map, bot_time now) { m_exit_cool_offs.note(map, now, m_config.risk); }
	/// <summary>The spot of the current (or last) hunt for the progress CSV: its key, the exp per hour the bot expects there now and what
	/// it measured (hours, visits). Empty key before the first hunt.</summary>
	struct spot_view
	{
		std::string key;
		double estimate = 0.0;
		double learned_exp_per_hour = 0.0;   // measured alone; 0 before a visit
		double learned_hours = 0.0;
		int visits = 0;
	};
	const spot_view& current_spot() const { return m_spot; }
	/// <summary>How dangerous the spot it hunts is for the recall rule (HH-0711, hunt_recall_danger, 0..1); 0 before its first spot.</summary>
	double hunt_danger() const { return m_hunt_danger; }

	/// <summary>The build creation spends by: the file's, else the personality's.</summary>
	build_kind build() const { return m_knowledge.build(); }
	const bot_knowledge& knowledge() const { return m_knowledge; }
	/// <summary>The character's total exp when it was first known this session (for exp per hour); nullopt before.</summary>
	std::optional<std::uint64_t> session_start_exp() const { return m_start_exp; }

private:
	/// <summary>The personality with the build it plays (the file's or inferred), which its supplies follow (HH-0670).</summary>
	personality social_traits() const;
	void on_character_known(const bot_session& session, bot_time now);
	void note(const bot_session& session, bot_time now);
	/// <summary>A plan thought (HH-0698): the goal scores of a choice (the chosen first) and the bot's state; the same line on the brain
	/// log when brain.decision_log and thoughts.to_log are set.</summary>
	void log_decision(const task_context& context, std::string_view scores) const;
	/// <summary>A hunt at the spot bot_spots rank_spots and pick_spot choose from the whole catalogue (HH-0669: the exp per hour it
	/// expects there, learned over its sessions, danger, curiosity, level band, depth), or first a William trip (william_task) when
	/// william_route says the city hall's teleport saves the walk; nullptr (logged) when no spot is reachable. note joins the decision
	/// line (why no city hall trip).</summary>
	std::unique_ptr<bot_task> make_hunt(task_context& context, double wander_score, std::string_view note);
	/// <summary>A city hall trip when the bot would join (wants_citizenship), is not backing off, and the draw says now: a traveller near
	/// the level 19 cap always goes, one already in its home town or farm mostly, any other often. nullptr otherwise; note says why
	/// for the decision line.</summary>
	std::unique_ptr<bot_task> make_civil_right(task_context& context, std::string& note);
	/// <summary>The stat plan of the bot's build: the file's, else a new one (logged).</summary>
	const stat_plan& settle_plan();
	/// <summary>Records the citizenship the character shows, once it differs from the file's: logged, and the file saved at once.</summary>
	void record_citizenship(const bot_session& session);
	/// <summary>Points the reporter at the pool of the bot's side (else its home town) and tells it the level and build.</summary>
	void point_shared(const bot_character& character);
	/// <summary>Follows a stat request out: taken, refused or timed out.</summary>
	void follow_stat_request(const bot_session& session, bot_time now);
	/// <summary>Sends the next batch by the plan; logged.</summary>
	void send_stat_batch(bot_session& session, bot_time now);
	/// <summary>A delay low..high stretched by the pause trait.</summary>
	bot_time paced(bot_time low, bot_time high);
	/// <summary>A death the session saw since the last tick: kept in the brain file (map, tile, killer, level, play time), the old
	/// forgotten, and the file saved at once. With no visit open, a death on the last visited spot's map within travel.bad_end_seconds
	/// of the visit's close is charged to that spot (died_leaving, charge_death).</summary>
	void record_death(const bot_session& session, bot_time now);
	/// <summary>The burst read for this tick (HH-0702): m_burst, and m_burst_damage and m_burst_round scaled by the share a slip sees. The
	/// slip is rolled once per episode, which ends after escape.burst_window_ms unarmed.</summary>
	void update_burst(const bot_session& session, int threat, bot_time now);
	/// <summary>A mage on a walk casts its stamina spell on itself (HH-0718, d-190), from update_survival: when stamina_to_cast says so (SP
	/// below magic.stamina_cast_sp_share, the mana floor kept) and nothing threatens it (no hit taken, no monster next to it, no burst, no
	/// hostile zone pressing it), the running walk or door's walk is held still (navigator::hold_steps) for the cast and goes on after the
	/// release. A cast the server refuses or leaves unpaid backs off magic.cast_backoff_seconds. Each cast is one log line.</summary>
	void update_stamina_cast(bot_session& session, bool pressed, int threat, bot_time now);
	/// <summary>What a task wants before the next goal (HH-0666): a rest when hurt, or the logout's rest when hurt or poisoned; nullptr
	/// otherwise.</summary>
	std::unique_ptr<bot_task> make_survival(task_context& context, bool leaving);
	/// <summary>The errand-due verdict now (errand_due on errand_state_of, the upgrade judged on the blacksmith's world.db stock, within
	/// the weapon budget less the spell due at home_town's tower, HH-0687).</summary>
	errand_call assess_errand(const bot_session& session, std::string_view home_town) const;
	/// <summary>A town errand when one is due and may start (errand_may_start); nullptr otherwise, note saying why not.</summary>
	std::unique_ptr<bot_task> make_errand(task_context& context, std::string& note);

	/// <summary>The player attacking it now (HH-0672): the last whose swing hit its tile within escape.attacker_memory_ms, where the rules
	/// let it land or its HP fell within attacked_window_ms; else, when its HP
	/// fell within attacked_window_ms and no NPC hit it, a player who cast within that window and may hit it (a spell names no target).</summary>
	const seen_entity* player_attacker(const task_context& context, bot_time now) const;
	/// <summary>Each player attacking it counts one attack in their grudge, once per pvp.attack_memory_seconds.</summary>
	void note_player_attacks(const task_context& context, bot_time now);
	/// <summary>The answer to a player's attack (answer_of on the odds against the answer line): a pvp_task, or the escape; cornered (no
	/// escape may start yet) it fights back where the rules let it, else nothing. Logged as a decision.</summary>
	std::unique_ptr<bot_task> answer_attack(task_context& context, const seen_entity& attacker, bot_time now);
	/// <summary>A fight it starts (see pvp_task): the player whose odds best beat its start line (verdict_accepted, not on cooldown, a bot
	/// only with pvp.attack_bots), its odds read through one slip roll; or, a timid bot facing a player whose grudge reaches grudge_avoid,
	/// its hunt asked to stop. nullptr otherwise.</summary>
	std::unique_ptr<bot_task> start_fight(task_context& context, bot_task& task, const invite_board& bots, bot_time now);
	/// <summary>Adds one to a count of a player's grudge (faded first), stamps it, and forgets the stale grudges.</summary>
	void add_to_grudge(std::string_view name, double grudge_record::* count);

	/// <summary>A stat request out: what it added and the character before it.</summary>
	struct stat_request
	{
		stat_block added;
		stat_block before;
		int failed_before = 0;
		bot_time sent_ms = 0;
	};

	const bot_config& m_config;
	const game_data& m_data;
	std::filesystem::path m_knowledge_dir;
	bot_knowledge m_knowledge;
	bool m_character_known = false;
	bool m_stays_traveller = false;   // a Traveller exploit finder (HH-0757)
	std::optional<bot_time> m_play_mark_ms;     // play time is added to the knowledge up to here
	bot_time m_next_save_ms = 0;
	std::optional<std::uint64_t> m_start_exp;
	hunt_counters m_counters;
	bool m_last_was_wander = false;
	bot_time m_next_no_spot_warning_ms = 0;

	// Stat spending and citizenship (HH-0665); reset at each login, the brain outlives its sessions
	int m_account_number = 0;
	shared_reporter m_shared;                     // HH-0699: set up by attach_shared, pointed at the faction's pool by update
	shared_store* m_shared_store = nullptr;
	std::string m_home_town;
	std::string m_pool_faction;                   // the faction m_shared reports to
	std::mt19937 m_random;
	std::optional<stat_request> m_stat_request;
	std::optional<bot_time> m_spend_at_ms;        // when the next batch is due
	std::optional<bot_time> m_unspent_since_ms;   // when the pool was first seen with points
	int m_seen_level = 0;
	bool m_was_traveller = false;                 // the character was a traveller when it became known this session
	bool m_odd_location_warned = false;           // the "neither NONE nor a town" line was logged this session
	int m_stat_refusals = 0;                      // this session
	bool m_stat_capped = false;                   // every stat is at cap: nothing to spend the points on until the pool grows
	int m_capped_pool = 0;                        // the pool when m_stat_capped was set
	bot_time m_civil_trip_after_ms = 0;           // no city hall trip before this (a failed trip)

	// Survival (HH-0666); reset at each login
	survival_guard m_survival;
	int m_seen_deaths = -1;                       // the session's death count already recorded; -1 before the first tick
	bool m_logout_rest_done = false;              // a leave rests at most once
	bool m_starving_warned = false;
	std::optional<bot_time> m_last_escape_ms;     // the last escape's start (may_escape_again's cooldown)
	burst_read m_burst;                           // the damage coming in (HH-0702), read by update_survival each tick
	int m_burst_damage = 0;                       // its expected damage over the look-ahead as the bot judges it; 0 with no burst
	int m_burst_round = 0;                        // one round of it (burst_round_damage)
	double m_burst_seen = 1.0;                    // the share of a burst it sees: below 1 after a slip, rolled once per episode
	bool m_burst_episode = false;                 // a burst episode is open: armed, or disarmed for less than escape.burst_window_ms
	std::optional<bot_time> m_burst_quiet_since_ms;   // when the burst last went unarmed; nullopt while armed
	unbeatable_hits m_unbeatable;                 // hits by monsters a hunt or defence will not fight (HH-0703), across defences
	std::optional<bot_time> m_escape_asked_until_ms;  // a hunt asked for an escape from such a hitter (ask_escape) until then
	std::string m_escape_asked_why;
	std::optional<hunting_spot> m_escape_route_spot;  // the ask's spot on the way (book_route_flee when the escape runs)

	// Errands (HH-0667); reset at each login
	std::optional<bot_time> m_last_errand_ms;     // the last errand's end
	std::optional<bot_time> m_errand_failed_ms;   // the last failed errand's end
	int m_cannot_carry_seen = 0;                  // the session's CannotCarryMoreItem count when the last errand ended
	bot_time m_next_urgent_check_ms = 0;
	bool m_urgent_errand = false;
	bot_time m_rest_pause_until_ms = 0;   // a rest hit escape.rest_max_seconds (HH-0728): no rest starts before this
	bool m_heal_trip = false;   // make_survival chose a trip to the shop to heal (HH-0727): make_errand starts it
	bool m_food_run_failed = false;   // the last errand left it starving with no food bought (errand_state::food_run_failed)
	int m_short_errands = 0;          // errands in a row that ended still out of supplies (HH-0769, errand_may_start)

	// Magic (HH-0668); reset at each login
	bool m_casting = true;                        // casting_mode's state: fights by spell (else with its weapon)
	bot_time m_melee_linger_until_ms = 0;         // a slip (HH-0688): the weapon stays in hand until here though its MP came back
	bot_time m_next_loadout_ms = 0;               // update_loadout's next check (HH-0687)
	int m_hands_release_slot = -1;                // a slot update_loadout released, waiting for ItemReleased
	bot_time m_hands_release_ms = 0;
	std::vector<int> m_refused_gear;              // cast gear item ids the server refused to equip; kept for the run (not reset at login)
	int m_unpaid_in_row = 0;
	std::deque<bool> m_recent_casts;              // the last answered casts, true for one a hit cut off (HH-0739)
	cast_tracker m_cast_trace;                    // HH-0763 item B: the outcome of each attack cast
	bot_time m_cast_backoff_until_ms = 0;
	spell_caster m_stamina_caster;                // the stamina spell on itself (HH-0718): its own caster, never a task's
	bot_time m_stamina_retry_ms = 0;              // no stamina cast before this (after a refused or unpaid one)
	std::optional<bot_time> m_study_refused_ms;

	// Travel (HH-0669); the spot and the last good spot are kept across the run's sessions (not in the brain file), the William
	// back-off is reset at each login
	spot_view m_spot;
	double m_hunt_danger = 0.0;                   // HH-0711: of m_spot, read when it was chosen
	std::string m_last_good_spot;                 // the spot it last hunted well (hysteresis, travel.last_spot_bonus)
	bot_time m_william_after_ms = 0;
	/// <summary>The last visit that closed without a death, for a death on the way out (record_death, travel.bad_end_seconds).</summary>
	struct closed_visit
	{
		hunting_spot spot;
		std::int64_t closed_unix = 0;
		double counted = 0.0;   // the bad end the close counted already (0..1)
	};
	std::optional<closed_visit> m_last_visit;     // reset at each login
	bool m_visit_open = false;                    // a hunt holds an open visit (note_visit_open .. note_spot_visit); reset at each login

	bot_social m_social;                          // chat, party and trade (HH-0670); reset at each login

	// PvP (HH-0672); reset at each login (the grudges are the brain file's)
	bot_time m_next_attack_check_ms = 0;
	std::optional<std::uint16_t> m_attacker_id;                        // the player attacking it at the last attack check
	bot_time m_next_answer_ms = 0;
	bot_time m_next_pvp_scan_ms = 0;
	bot_time m_pvp_after_ms = 0;                                       // no fight started before this
	std::map<std::string, bot_time, std::less<>> m_pvp_target_after;   // name -> no fight started with them before this
	std::map<std::string, bot_time, std::less<>> m_attack_noted;       // name -> their last attack counted in the grudge
	std::map<std::string, bot_time, std::less<>> m_avoided;            // name -> a hunt left for them; not again before this

	// Hostile units (HH-0695); rebuilt from the view, so a login starts empty
	/// <summary>How the bot reads one unit's zone while it stays in view (one slip roll a sighting).</summary>
	struct hazard_read
	{
		std::uint16_t id = 0;
		std::uint32_t life = 0;   // seen_entity.life: a reused id is another unit
		int radius = 0;
		bot_time seen_ms = 0;     // the last refresh that saw it; one that did not drops the read
	};
	std::vector<hazard_zone> m_hazards;
	std::vector<hazard_read> m_hazard_reads;
	bot_time m_next_hazard_ms = 0;
	bot_time m_step_aside_after_ms = 0;
	/// <summary>How the bot judges one monster kind rested (judge_kind).</summary>
	struct kind_verdict
	{
		bool refused = false;   // refuses_rested
		bool lethal = false;    // a lethal mark (update_threats)
		bool gated = false;     // lethal by the prey gate's hit rule alone
	};
	/// <summary>The verdict on the kind config_id for character (cast_frames_ms its cast frames), from the cache or judged now; all false
	/// and not cached before the character is known.</summary>
	kind_verdict judge_kind(const bot_character& character, bot_time cast_frames_ms, int config_id, bot_time now);
	/// <summary>What view shows, for the place beliefs (HH-0792): each monster (exp and HP), lethal as judge_kind says, and each player,
	/// hostile when of the other side or a criminal.</summary>
	std::vector<place_sight> sights_of(const bot_session& session, bot_time now);
	threat_memory m_threats;                      // HH-0788: kept across logins, escapes and maps
	place_beliefs m_places;                       // HH-0792: kept across logins, hunts and maps
	exit_cool_offs m_crowd_cool_offs;             // HH-0792: spots (by key) left for a crowd, not chosen again for a while
	exit_cool_offs m_exit_cool_offs;              // HH-0791: maps left for a lethal mark closing, not chosen again for a while
	std::map<int, kind_verdict> m_lethal_verdicts;   // judge_kind's cache, by kind
	bot_time m_lethal_judged_ms = 0;              // when the cache was last cleared
};

} // namespace hb::bot_host
