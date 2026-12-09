// bot_threat.h: the bot's threat memory (HH-0788, IQ 2 of HH-0786): every monster it saw, where it was heading and whether it would
// kill the bot, kept per map through escapes and doors; the pure predictions read from it; and the exit discipline built on them
// (HH-0791, IQ 5).

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_map.h"
#include "bot_survival.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace hb::bot_host
{

class game_data;
class world_view;
struct bot_character;
struct fighter;
struct monster_stats;
struct npc_info;
struct seen_entity;

/// <summary>How far a monster's spell reaches (a lightning: 9 tiles across), the reach of any kind with a magic level.</summary>
constexpr int spell_reach_tiles = 9;

/// <summary>How the bot judges a monster kind for the memory (bot_brain::judge_kind): lethal, and whether only the prey gate's hit rule
/// makes it so (a hunt that dropped the gate fights such a kind).</summary>
/// <tags>threat memory</tags>
struct threat_judgement
{
	bool lethal = false;
	bool gated = false;
};

/// <summary>One monster the bot saw (HH-0788): where it was last, where it was heading, and whether it would kill the bot.</summary>
/// <tags>threat memory, risk</tags>
struct threat_mark
{
	std::uint16_t id = 0;
	std::uint32_t life = 0;          // seen_entity.life: a reused id is another monster
	int config_id = -1;
	std::string map;
	tile_pos tile;                   // where it was last seen
	tile_pos previous;               // the tile before its last step
	tile_pos heading;                // its last step, each axis -1..1; 0, 0 standing or unknown
	bot_time first_seen_ms = 0;
	bot_time last_seen_ms = 0;
	bot_time last_step_ms = 0;       // the refresh that saw its last step
	bot_time step_ms = 0;            // its time a step (npc_info::action_time)
	int reach = 1;                   // how near it hits from (threat_reach)
	bool lethal = false;             // threat_judgement::lethal
	bool gated = false;              // threat_judgement::gated: lethal by the prey gate alone
	int closing_steps = 0;           // seen_entity.closing_steps when last seen
};

/// <summary>One sight of a monster in view, what threat_memory::observe takes.</summary>
/// <tags>threat memory</tags>
struct threat_sight
{
	std::uint16_t id = 0;
	std::uint32_t life = 0;
	int config_id = -1;
	tile_pos tile;
	std::uint8_t dir = 0;            // seen_entity::dir: 1..8 a move's direction, 0 none
	int closing_steps = 0;
	bot_time step_ms = 0;
	int reach = 1;
	threat_judgement judged;
};

/// <summary>The step a direction takes (1..8, hb::shared::direction's offsets); 0, 0 for 0 or a value past 8.</summary>
tile_pos heading_of_dir(std::uint8_t dir);
/// <summary>The step from from towards to, each axis -1..1 (the heading when no direction came).</summary>
tile_pos heading_of_step(tile_pos from, tile_pos to);
/// <summary>How near npc hits from: spell_reach_tiles for a kind with a magic level, else its attack range (at least 1).</summary>
int threat_reach(const npc_info& npc);
/// <summary>The sight of npc in view, a kind of info, as judged.</summary>
threat_sight sight_of(const seen_entity& npc, const npc_info& info, threat_judgement judged);

/// <summary>Where mark is now by its heading (HH-0788): its last tile plus its heading x min(the steps of step_ms since it was last seen,
/// max_steps). Its last tile when it stands or step_ms is 0.</summary>
/// <tags>threat memory, prediction</tags>
tile_pos predicted_tile(const threat_mark& mark, bot_time now, bot_time step_ms, int max_steps);

/// <summary>The seconds until mark, walking on along its heading a step every step_ms and stopping after max_steps from where it was last
/// seen, is within reach tiles of self (HH-0788); 0 when it is already. nullopt when it is not coming: standing out of reach, walking
/// away, or stopped short of reach.</summary>
/// <tags>threat memory, prediction</tags>
std::optional<double> contact_eta(const threat_mark& mark, tile_pos self, bot_time now, bot_time step_ms, int reach, int max_steps);

/// <summary>Whether the bot would not fight npc (refuses_fight; HH-0773), judged by the fight it would have: a caster by its best spell
/// for it with its weapon record (learned) set aside. The one judge of the route dangers' spawn areas, the threat memory's lethal marks
/// and the detour's shunned monsters.</summary>
/// <tags>threat memory, planner, refusal</tags>
bool refuses_as_judged(const magic_settings& magic, const game_data& data, const bot_character& character, const npc_info& npc,
	const monster_stats* learned, const fighter& me, bool by_spell, bot_time cast_cycle, int potion_mp);

/// <summary>The bot's threat memory (HH-0788): one mark a monster seen, per map, kept for risk.sight_memory_seconds after it was last
/// seen. Owned by the brain, so an escape that replaces a hunt and a door round trip keep it. Draws nothing.</summary>
/// <tags>threat memory, risk</tags>
class threat_memory
{
public:
	/// <summary>A sight on map at now: the mark of its id and life is moved (heading from its dir, else from the tile delta; dropped when
	/// it stood rules.standing_steps step times), or added; a mark of its id with another life is another monster and goes.</summary>
	void observe(std::string_view map, const threat_sight& sight, bot_time now, const risk_settings& rules);
	/// <summary>One refresh on map (bot_brain::update_hazards): every monster in view (exp and HP) observed as judge rules its kind; each
	/// mark on map whose id the view learnt died since (world_view::lives_of: a dying seen, or a corpse come into view) dropped; once the
	/// bot has been on map rules.exit_sight_ms, each mark not in view whose predicted tile the view should show (in_sight) dropped too
	/// (HH-0791: it left or died unseen); then forget.</summary>
	void feed(std::string_view map, const world_view& view, const game_data& data, const std::function<threat_judgement(int config_id)>& judge,
		const risk_settings& rules, bot_time now);
	/// <summary>Drops the marks last seen rules.sight_memory_seconds ago or more, then the harmless and then the oldest past rules.max_marks.</summary>
	void forget(const risk_settings& rules, bot_time now);
	const std::vector<threat_mark>& marks() const { return m_marks; }
	/// <summary>The mark of id on map, or nullptr.</summary>
	const threat_mark* find(std::string_view map, std::uint16_t id) const;
	/// <summary>Where each lethal mark on map is predicted to be (predicted_tile with its own step time), the route dangers' sightings;
	/// with gate_dropped the marks lethal by the prey gate alone are left out.</summary>
	std::vector<tile_pos> predicted_lethal(std::string_view map, bot_time now, int max_steps, bool gate_dropped) const;
	/// <summary>The first lethal mark on map other than except_id whose contact_eta at tile (its own step time and reach) is under
	/// seconds, or nullptr; with gate_dropped the marks lethal by the prey gate alone are left out.</summary>
	const threat_mark* contact_before(std::string_view map, tile_pos tile, bot_time now, double seconds, std::uint16_t except_id, int max_steps,
		bool gate_dropped) const;
	/// <summary>The hunt's prey rule (HH-0788): the lethal mark that would reach prey (prey_id at tile) within the fight's
	/// fight_seconds plus rules.contact_margin_seconds (contact_before), or nullptr.</summary>
	const threat_mark* closes_on_prey(std::string_view map, tile_pos tile, std::uint16_t prey_id, bot_time now, double fight_seconds,
		const risk_settings& rules, bool gate_dropped) const;

private:
	std::vector<threat_mark> m_marks;
	std::string m_fed_map;            // the map the last feed was on
	bot_time m_fed_since_ms = 0;      // when the feeds on it began (in_sight drops wait rules.exit_sight_ms for the view to fill)
};

/// <summary>Whether the view would show tile from self: strictly inside the client's view (hb::shared::view RangeX x RangeY), so a
/// monster on its edge is not taken for one gone.</summary>
/// <tags>threat memory, view</tags>
bool in_sight(tile_pos tile, tile_pos self);

/// <summary>What an escape's flight legs shun of the memory (HH-0788): each lethal mark on map with a target search range, where it is
/// predicted to be (rules.predict_max_steps), its radius that range capped by cap, unless the bot is already within it; a mark in view
/// that is not walking on is left out (in_view says which ids are: shunned_monsters counts those).</summary>
/// <tags>threat memory, escape</tags>
std::vector<leg_shun> lethal_leg_shuns(const threat_memory& memory, std::string_view map, const game_data& data, tile_pos self, int cap,
	const std::function<bool(std::uint16_t id)>& in_view, const risk_settings& rules, bot_time now);

/// <summary>How a hunt leaves its spot (HH-0791, exit discipline).</summary>
/// <tags>exit, risk</tags>
enum class exit_way : std::uint8_t
{
	recall,   // a recall scroll
	door,     // the nearest door that leads somewhere no worse (escape_door_from)
	walk,     // neither: it walks out
};

/// <summary>The name of an exit way, for the logs.</summary>
std::string_view exit_way_name(exit_way way);

/// <summary>What plan_exit chooses from.</summary>
/// <tags>exit, risk</tags>
struct exit_options
{
	bool recall = false;                 // a recall scroll held
	bot_time lock_left_ms = 0;           // the server's recall lock still up (survival_guard::recall_lock_left)
	bot_time read_ms = 0;                // risk.recall_read_ms
	std::optional<int> door_tiles;       // the nearest door's tiles; nullopt when there is none within risk.exit_door_max_tiles
	bot_time run_step_ms = 0;            // movement.run_step_interval_ms
	int walk_tiles = 0;                  // what a walk out counts (risk.exit_door_max_tiles)
};

/// <summary>A hunt's way off its spot (HH-0791): made at arrival, its door looked for again every risk.exit_refresh_ms, its time read
/// afresh as the recall lock runs.</summary>
/// <tags>exit, risk</tags>
struct exit_plan
{
	exit_way way = exit_way::walk;
	int door_tiles = 0;
	double exit_seconds = 0.0;           // the time to safety
};

/// <summary>The quicker of the recall (the lock left plus the read) and the door (its tiles at the run's step); a walk out of walk_tiles
/// when there is neither.</summary>
/// <tags>exit, risk</tags>
exit_plan plan_exit(const exit_options& options);

/// <summary>One lethal mark as the exit check weighs it.</summary>
/// <tags>exit, risk</tags>
struct exit_threat
{
	std::uint16_t id = 0;
	int config_id = -1;
	double eta = 0.0;           // seconds until it is in reach of the bot (contact_eta); infinity when it is not coming
	double eta_exit = 0.0;      // until it is in reach of the exit's tile (the bot's own for a recall or a walk)
	double damage_rate = 0.0;   // HP a second once in reach (mark_damage_rate), x confidence
	double confidence = 1.0;    // 1 seen within risk.exit_sight_ms, fading to 0 over as long again
};

/// <summary>What npc takes from the bot a second in reach: its average hit (learned's damage a hit once learned has samples kills or
/// more, else its npc_configs min and max) x monster_hit_chance, once every action_time. A caster's spells are counted as its melee:
/// npc_configs holds no spell damage (unverified for the helhound).</summary>
/// <tags>exit, risk</tags>
double mark_damage_rate(const npc_info& npc, const monster_stats* learned, int samples);

/// <summary>The lethal marks on map coming in reach of self or of exit_tile (with gate_dropped not those lethal by the prey gate alone)
/// and seen within twice rules.exit_sight_ms, each with its contact times, its confidence and damage_rate's answer x that confidence. No
/// exit_tile: the bot's own. A mark out of sight longer counts for nothing: its prediction may hold it in reach long after it left.</summary>
/// <tags>exit, risk</tags>
std::vector<exit_threat> exit_threats(const threat_memory& memory, std::string_view map, tile_pos self, std::optional<tile_pos> exit_tile,
	bot_time now, const risk_settings& rules, bool gate_dropped, const std::function<double(const threat_mark&)>& damage_rate);

/// <summary>What the exit check says (exit_check).</summary>
/// <tags>exit, risk</tags>
struct exit_verdict
{
	bool leave = false;
	std::string_view why;                 // "exit unsafe" or "contact coming"; empty when it stays
	std::uint16_t mark = 0;               // the mark that decided it
	double margin = 0.0;                  // exit_margin: the time to death against the marks in reach before the exit, minus its time
	double run_damage = 0.0;              // the damage the run to the exit would take
};

/// <summary>HH-0791: whether a hunt with hp leaves by plan now. "exit unsafe": hp under rules.exit_hp_reserve x the damage the run would
/// take (each threat's rate over the run's time left once it reaches the bot or the exit); "contact coming": a threat at full confidence
/// would reach the bot within the exit's time plus rules.contact_margin_seconds, for a recall or a door only (a walk out is no faster than
/// staying). Draws nothing.</summary>
/// <tags>exit, risk</tags>
exit_verdict exit_check(int hp, const std::vector<exit_threat>& threats, const exit_plan& plan, const risk_settings& rules);

/// <summary>Whether a leaving hunt reads its recall scroll (HH-0791): a risk leave always, whatever its depth; any other only past
/// travel.deep_free_doors with travel.deep_recall_on_leave.</summary>
/// <tags>exit, risk, recall</tags>
bool reads_leaving_recall(bool risk_leave, int depth, const travel_settings& travel);

/// <summary>The maps a bot left for a lethal mark closing (HH-0791): none is chosen again for risk.exit_cool_off_seconds, so a door leave
/// does not walk straight back into it. Owned by the brain; draws nothing.</summary>
/// <tags>exit, risk, spots</tags>
class exit_cool_offs
{
public:
	/// <summary>A contact-coming leave from map at now.</summary>
	void note(std::string_view map, bot_time now, const risk_settings& rules);
	/// <summary>Any key (HH-0792: a spot left for a crowd, by its key) cooling for cool_ms from now.</summary>
	void note_for(std::string_view key, bot_time now, bot_time cool_ms);
	/// <summary>Whether map is still cooling off at now.</summary>
	bool cooling(std::string_view map, bot_time now) const;

private:
	std::vector<std::pair<std::string, bot_time>> m_until;   // map -> when it may be chosen again
};

} // namespace hb::bot_host
