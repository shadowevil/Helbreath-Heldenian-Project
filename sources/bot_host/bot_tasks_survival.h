// bot_tasks_survival.h: running and resting (HH-0666): the escape from a fight it is losing (flee, recall, rest) and a rest between
// fights or before a logout.

#pragma once

#include "bot_magic.h"
#include "bot_planner.h"
#include "bot_tasks.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

/// <summary>Escape or rest. An escape walks away from what hits it, reads a recall scroll once untouched for the server's 10 s, then
/// rests where the recall put it; a rest moves off from monsters near it, then stands until its HP is back.</summary>
/// <tags>bot task, survival, escape, recall, rest</tags>
/// <remarks>
/// - Flee: legs of flee_distance tiles or more away from the attacker (walk_away_tiles), out of the danger zones, while hits keep
///   coming, at most max_flee_legs. The attacker is any NPC that hit it within escape.attacker_memory_ms, from any range (HH-0693: a war unit
///   of the other town shoots from 3 tiles and is no prey); with none seen, the nearest monster; with none near while hits come, any
///   way off (flee_from). A hit while it waits for the recall lock starts another leg: the lock never runs out under hits. Every starter monster acts once in 1.0-2.1 s (npc_configs action_time) against the bot's 0.56 s
///   step, so a few legs break contact.
/// - Recall: the server refuses a recall within 10 s of an attack or spell hit (poison does not count, item_manager.cpp; reactions.cpp
///   record_damage_time), so it waits that out (with a human's extra moment) after its last hit; then survival_guard::use_recall. The
///   teleport arrives as init data (session.placements() moves): a traveller lands on default, a citizen of level 80 or less on its
///   farm, above that in its town. A refusal (kept scroll, notice.recall.restricted) waits again, at most max_recall_tries. With no
///   scroll a mage that knows the recall spell (magic.recall_spell, its hands free, the MP for it) casts it (HH-0668: precast, frames,
///   release; a cast cut off by a hit waits the lock out again); else it rests where the flight ended.
/// - A mage with free hands heals by spell while it rests (heal_to_cast), standing still for each cast.
/// - Rest: off from any monster within rest_clearance tiles first (settle legs), combat mode off, then stand, now and then a step or
///   two, until HP reaches the rest share (the logout share for a logout's rest, and no poison). Its HP must rise between checks
///   progress_check_ms apart (two regeneration ticks of 15 s): after max_stalls checks without, it gives up (hunger 0 stops all
///   regeneration until it eats, regen_manager.cpp). Bounded by rest_limit_ms (logout_rest_limit_ms before a logout) from the first
///   rest's start. A monster hitting it is answered (hit_answer), then it settles again.
/// - Cornered (no flight leg, waiting out the recall lock): a monster hitting it is answered (hit_answer) rather than stood under; a
///   new escape replaces this one only after may_escape_again (it broke contact and rested; never within escape_cooldown_ms).
/// - A death ends it (the restart heals). A stop request ends a plain rest at once and an escape once it settles or rests (the flight
///   and recall finish first: they are the way out); a logout's rest finishes (it is bounded by logout_rest_limit_ms).
/// </remarks>
class survival_task : public bot_task
{
public:
	enum class mode : std::uint8_t
	{
		escape,        // flee, recall, rest
		rest,          // between fights
		logout_rest,   // before a logout: until the logout share and no poison
	};

	survival_task(task_context& context, mode kind, std::string reason);

	std::string_view name() const override { return m_mode == mode::escape ? "escape" : "rest"; }
	std::string_view phase_name() const override;
	task_result update(task_context& context, bot_time now) override;
	bool busy_fighting() const override { return m_phase == phase::flee || m_hits.active(); }
	/// <summary>Whether it is running now (starting, fleeing or recalling); a stop request waits until it settles or rests.</summary>
	bool running_away() const { return m_phase == phase::starting || m_phase == phase::flee || m_phase == phase::recall; }
	/// <summary>Whether the escape got away: a flight leg walked, or a recall taken.</summary>
	bool broke_contact() const { return m_flee_legs > 0 || m_recalled; }
	/// <summary>When its rest began, while it rests; nullopt otherwise.</summary>
	std::optional<bot_time> resting_since() const { return m_phase == phase::rest ? m_rest_started_ms : std::nullopt; }

	static constexpr int flee_distance = 9;
	static constexpr int max_flee_legs = 6;
	static constexpr int max_recall_tries = 3;
	static constexpr int rest_clearance = 7;
	static constexpr int max_settle_legs = 3;
	static constexpr int max_stalls = 2;
	static constexpr bot_time recall_lock_ms = 10500;            // the server's 10 s and a little
	static constexpr bot_time recall_answer_ms = 5000;
	static constexpr bot_time escape_limit_ms = 3 * 60 * 1000;   // flee and recall, before it rests anyway
	static constexpr bot_time rest_limit_ms = 8 * 60 * 1000;
	static constexpr bot_time logout_rest_limit_ms = 3 * 60 * 1000;
	static constexpr bot_time progress_check_ms = 35000;
	static constexpr bot_time hit_memory_ms = 2500;              // a hit this recent keeps it fleeing

private:
	enum class phase : std::uint8_t
	{
		starting,
		flee,
		recall,
		settle,
		rest,
		done,
	};

	void begin(task_context& context, bot_time now);
	/// <summary>Notes when an attack (not poison) last hurt it.</summary>
	void track_hits(const task_context& context, bot_time now);
	/// <summary>Whether an attack hurt it within hit_memory_ms (the escape's start counts as one; a refused recall does not).</summary>
	bool hit_lately(bot_time now) const;
	/// <summary>One flight leg away from what hits it (flee_from); false when no leg could start. Boxed in, the next try waits
	/// escape.leg_retry_ms.</summary>
	bool flee_leg(task_context& context, bot_time now);
	void update_flee(task_context& context, bot_time now);
	void update_recall(task_context& context, bot_time now);
	/// <summary>A leg off from the nearest monster within rest_clearance, or the rest when none is near (or the legs are spent).</summary>
	void settle(task_context& context, bot_time now);
	void update_settle(task_context& context, bot_time now);
	void start_rest(task_context& context, bot_time now);
	void update_rest(task_context& context, bot_time now);
	/// <summary>The nearest monster (prey) within reach tiles; nullopt when none.</summary>
	std::optional<tile_pos> nearest_monster(const task_context& context, int reach) const;
	/// <summary>Walks to one of tiles away from away_from, min_from or more steps; false when none could start.</summary>
	bool walk_away(task_context& context, tile_pos away_from, int min_from);
	/// <summary>Whether the rest's goal is met: the HP share, and for a logout no poison.</summary>
	bool rested(const task_context& context) const;
	void finish(task_context& context, bot_time now, std::string_view why);
	/// <summary>An escape's rest that gave up (time up, HP not coming back) ends without the HP it fled for: asks the thought stream
	/// whether it should have got away another way (HH-0698). Nothing for a rest that is not an escape's.</summary>
	void ask_failed_escape(const task_context& context, bot_time now, std::string_view why) const;
	/// <summary>Drives a cast out (the recall spell, a heal): its release starts the recall's answer wait; a recall that went nowhere
	/// before its release spent a try (max_recall_tries, then it settles) and waits the recall lock out again. Every outcome goes to the brain.</summary>
	void update_cast(task_context& context, bot_time now);
	/// <summary>Whether it would cast the recall spell (no scroll): it knows it, recall_spell is on, it has the MP (held items are
	/// released before the cast, spell_caster::free_hands).</summary>
	bool can_cast_recall(const task_context& context) const;

	mode m_mode;
	std::string m_reason;
	phase m_phase = phase::starting;
	std::vector<danger_zone> m_zones;
	int m_seen_deaths = 0;
	int m_checked_hp = 0;
	std::optional<bot_time> m_last_hit_ms;      // the recall lock's start: a hit, or a refused recall (wait it out again)
	std::optional<bot_time> m_last_damage_ms;   // a real hit only (hit_lately)
	bot_time m_started_ms = 0;
	int m_flee_legs = 0;
	bot_time m_next_leg_try_ms = 0;              // boxed in: no leg is tried before this (escape.leg_retry_ms)
	int m_settle_legs = 0;
	// Recall
	std::optional<bot_time> m_recall_sent_ms;
	bot_time m_recall_wait_ms = recall_lock_ms;
	int m_recall_tries = 0;
	int m_placements_before = 0;
	int m_refused_before = 0;
	int m_restricted_before = 0;
	bool m_recalled = false;
	// Rest
	std::optional<bot_time> m_rest_started_ms;   // the first rest's start: a defence and a settle again do not restart the limit
	bot_time m_next_check_ms = 0;
	bot_time m_next_shuffle_ms = 0;
	int m_check_hp = 0;
	int m_stalls = 0;
	int m_hp_at_rest = 0;
	hit_answer m_hits;
	spell_caster m_caster;   // the recall spell or a heal (HH-0668)
};

} // namespace hb::bot_host
