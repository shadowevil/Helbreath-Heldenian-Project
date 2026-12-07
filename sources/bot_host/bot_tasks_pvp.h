// bot_tasks_pvp.h: a fight with one player (HH-0672, d-168), started by the brain's choice or as its answer to an attack, and what the
// bot reads of itself and of players for the PvP rules (bot_pvp.h).

#pragma once

#include "bot_magic.h"
#include "bot_pvp.h"
#include "bot_tasks.h"
#include "bot_world_view.h"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace hb::bot_host
{

/// <summary>The bot as the PvP rules read it: its side, its PK count, Civilian by its location, its tile.</summary>
pvp_fighter self_fighter(const bot_session& session);
/// <summary>A player in view as the PvP rules read them.</summary>
pvp_fighter fighter_of(const seen_entity& player);
/// <summary>Whether a player in view is in the bot's party (by name).</summary>
bool in_own_party(const bot_session& session, const seen_entity& player);
/// <summary>What hitting a player in view would be where they both stand now.</summary>
pvp_verdict::type verdict_now(const task_context& context, const seen_entity& player);
/// <summary>Whether a player's swing at the bot's tile counts as an attack: the server relays a swing it refuses to land (combat_manager.cpp
/// checks after the motion), so it counts when the rules let it land, or when the bot's HP fell (not to poison) within
/// bot_brain::attacked_window_ms (today's server is laxer than the bot's rules, HH-0673).</summary>
bool player_swing_counts(const bot_session& session, const game_data& data, const seen_entity& player, bot_time now);

/// <summary>What the odds against one player are made of (pvp_odds), as the bot reads them now.</summary>
/// <tags>pvp, odds</tags>
struct pvp_reading
{
	pvp_strength me;
	pvp_strength them;
	double wins = 0.0;      // its record against them (grudge), faded
	double losses = 0.0;
	double odds = 1.0;      // before any slip
};

/// <summary>The odds against a player in view: the bot's level, worn gear and HP share, the target's level from its gear and the map
/// (estimate_level), its gear, its HP share from the damage seen, the players of each side within pvp.numbers_radius (the bot's side
/// and party round it, the target's side round the target), and the bot's record against them.</summary>
/// The target's HP reads from the damage seen on it within pvp.damage_window_ms only: players drink and heal, so older damage says
/// nothing (and a strong player hit long ago must not read as nearly dead).
pvp_reading read_odds(const task_context& context, const seen_entity& player, bot_time now);

/// <summary>A reading's sides for a log line: "level 40 vs ~60, gear 2000 vs 9000, HP 100% vs ~50%, 1 vs 2".</summary>
std::string describe_reading(const pvp_reading& reading);

/// <summary>One fight with one player: closes in and swings (a caster casting by spell casts its best single-target attack spell from its
/// drawn distance), until the target dies, leaves sight, steps where the rules forbid the fight, the odds turn, or time runs out.</summary>
/// <tags>bot task, pvp, combat</tags>
/// <remarks>
/// - Each tick: the verdict is read again (a target stepping into a no-attack area or its own town ends the fight; so does a party
///   join). Every pvp.scan_ms the odds are read again; under pvp.leave_odds_share of its line (the answer line for an answer, the start
///   line for a fight it started) it breaks off; a cornered fight never does, but ends once its attacker has not
///   hit it for escape.attacker_memory_ms. Losing on HP is the escape's (wants_escape runs before every task).
/// - Kill: the target dies within pvp.kill_credit_ms of its last blow that landed (its hits rose within pvp.hit_landing_ms of a swing) or
///   spell released, or within pvp.hit_landing_ms of a swing (the killing hit's damage entry comes with the death, the target gone from
///   view): its kill (brain note_pvp_end, a win in its grudge).
///   Loot (2.20 has no owner on a dropped item; the courtesy is the bot's, d-159): only after its own kill, only items that fell on the
///   victim's death tile within world_view::drop_match_ms of the death, each judged by judge_item, within pvp.loot_window_ms.
/// - Ends: the target out of sight, not reached in approach_timeout_seconds, max_fight_seconds, a death (its own: the brain notes the
///   loss at the restart). It turns nothing off: the next task's own rules do.
/// </remarks>
class pvp_task : public bot_task
{
public:
	/// <summary>Why the fight began: one it started (its start line holds it), an answer to an attack (the answer line), or an answer
	/// with no escape left (cornered: the odds never end it, only the rules, the timeouts or a death).</summary>
	enum class kind : std::uint8_t
	{
		start,
		answer,
		cornered,
	};

	/// <summary>A fight with target; reason goes to the log.</summary>
	pvp_task(task_context& context, const seen_entity& target, kind why, std::string reason);

	std::string_view name() const override { return "pvp"; }
	std::string_view phase_name() const override;
	task_result update(task_context& context, bot_time now) override;
	bool busy_fighting() const override { return m_phase != phase::loot; }
	void abandon(task_context& context, bot_time now, bool losing_fight) override;
	bool answering() const { return m_kind != kind::start; }

private:
	enum class phase : std::uint8_t
	{
		approach,
		fight,
		loot,
	};

	/// <summary>Ends the fight: logged, the brain told (cooldowns, a win), any cast given up.</summary>
	task_result finish(task_context& context, bot_time now, bool won, std::string_view why);
	/// <summary>Tells the brain the fight ended (note_pvp_end), once.</summary>
	void note_end(task_context& context, bool won, bot_time now);
	/// <summary>Whether the fight should go on: the verdict, the odds every scan_ms, the timeouts; why holds the reason when not.</summary>
	bool still_on(task_context& context, const seen_entity& target, bot_time now, std::string& why);
	void update_approach(task_context& context, const seen_entity& target, bot_time now);
	void update_fight(task_context& context, const seen_entity& target, bot_time now);
	/// <summary>A cast at the target (by spell): true when it fights by spell this tick (a cast running or sent, or it waits for one).</summary>
	bool fight_by_spell(task_context& context, const seen_entity& target, bot_time now);
	task_result update_loot(task_context& context, bot_time now);
	bool in_reach(tile_pos from, tile_pos target) const;

	std::uint16_t m_target = 0;
	std::string m_name;
	kind m_kind = kind::start;
	std::string m_reason;
	phase m_phase = phase::approach;
	bool m_started = false;
	bool m_noted = false;                     // note_end ran
	bot_time m_started_ms = 0;
	bot_time m_approach_since_ms = 0;
	bot_time m_next_odds_ms = 0;
	bot_time m_next_replan_ms = 0;
	std::optional<tile_pos> m_walk_target_tile;
	std::optional<bot_time> m_last_blow_ms;   // its last blow that landed (the target's hits rose after its swing) or spell released
	std::optional<bot_time> m_swing_sent_ms;  // its last swing sent, waiting for the hit to show
	int m_target_hits = 0;                    // the target's hits_taken last seen
	int m_swings = 0;
	int m_seen_deaths = 0;
	// Magic (HH-0668's caster, reused)
	spell_caster m_caster;
	bool m_by_spell = false;
	int m_cast_distance = 1;
	// Loot after its kill
	tile_pos m_death_tile;
	bot_time m_death_ms = 0;
	bot_time m_loot_until_ms = 0;
	int m_picked = 0;
	std::optional<int> m_obtained_before;
};

} // namespace hb::bot_host
