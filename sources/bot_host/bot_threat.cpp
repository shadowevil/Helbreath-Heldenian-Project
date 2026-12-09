// bot_threat.cpp: the bot's threat memory (HH-0788).

#include "bot_threat.h"
#include "bot_game_data.h"
#include "bot_knowledge.h"
#include "bot_magic.h"
#include "bot_planner.h"
#include "bot_tasks.h"
#include "bot_world_view.h"
#include "game/direction_helpers.h"
#include "net_constants.h"
#include <algorithm>
#include <cstdlib>
#include <limits>

namespace hb::bot_host
{

tile_pos heading_of_dir(std::uint8_t dir)
{
	if (dir < 1 || dir > 8) return {};
	namespace offsets = hb::shared::direction;
	return {offsets::OffsetX[dir], offsets::OffsetY[dir]};
}

tile_pos heading_of_step(tile_pos from, tile_pos to)
{
	return {(to.x > from.x) - (to.x < from.x), (to.y > from.y) - (to.y < from.y)};
}

int threat_reach(const npc_info& npc)
{
	return npc.magic_level > 0 ? spell_reach_tiles : std::max(npc.attack_range, 1);
}

threat_sight sight_of(const seen_entity& npc, const npc_info& info, threat_judgement judged)
{
	return {npc.id, npc.life, npc.config_id, npc.tile, npc.dir, npc.closing_steps, static_cast<bot_time>(std::max(info.action_time, 0)),
		threat_reach(info), judged};
}

/// <summary>Whether a reader counts mark: lethal, and with the prey gate dropped not lethal by the gate alone.</summary>
static bool counts(const threat_mark& mark, bool gate_dropped)
{
	return mark.lethal && !(gate_dropped && mark.gated);
}

/// <summary>Whether the mark stands or no step time is known: no walk is predicted.</summary>
static bool still(const threat_mark& mark, bot_time step_ms)
{
	return step_ms <= 0 || (mark.heading.x == 0 && mark.heading.y == 0);
}

/// <summary>The mark's tile after steps steps along its heading.</summary>
static tile_pos walked(const threat_mark& mark, int steps)
{
	return {mark.tile.x + mark.heading.x * steps, mark.tile.y + mark.heading.y * steps};
}

tile_pos predicted_tile(const threat_mark& mark, bot_time now, bot_time step_ms, int max_steps)
{
	if (still(mark, step_ms) || now <= mark.last_seen_ms) return mark.tile;
	const bot_time steps = (now - mark.last_seen_ms) / step_ms;
	return walked(mark, static_cast<int>(std::min<bot_time>(steps, std::max(max_steps, 0))));
}

std::optional<double> contact_eta(const threat_mark& mark, tile_pos self, bot_time now, bot_time step_ms, int reach, int max_steps)
{
	const bot_time elapsed = std::max<bot_time>(now - mark.last_seen_ms, 0);
	const int cap = std::max(max_steps, 0);
	const int walked_now = still(mark, step_ms) ? 0 : static_cast<int>(std::min<bot_time>(elapsed / step_ms, cap));
	int distance = chebyshev(walked(mark, walked_now), self);
	if (distance <= reach) return 0.0;
	if (still(mark, step_ms)) return std::nullopt;
	for (int step = walked_now + 1; step <= cap; ++step)
	{
		const int next = chebyshev(walked(mark, step), self);
		if (next >= distance) return std::nullopt;   // walking past or away from it
		if (next <= reach) return std::max<bot_time>(step * step_ms - elapsed, 0) / 1000.0;
		distance = next;
	}
	return std::nullopt;
}

bool refuses_as_judged(const magic_settings& magic, const game_data& data, const bot_character& character, const npc_info& npc,
	const monster_stats* learned, const fighter& me, bool by_spell, bot_time cast_cycle, int potion_mp)
{
	fighter judged = me;
	monster_stats cast_record;
	if (const auto by_cast = by_spell ? spell_fighter(magic, data, character, npc, me, cast_cycle, potion_mp, false) : std::nullopt)
	{
		judged = by_cast->me;
		if (learned)
		{
			cast_record = *learned;
			cast_record.swings_to_kill = 0.0;
			learned = &cast_record;
		}
	}
	return refuses_fight(npc, learned, judged);
}

void threat_memory::observe(std::string_view map, const threat_sight& sight, bot_time now, const risk_settings& rules)
{
	std::erase_if(m_marks, [&](const threat_mark& mark) { return mark.map == map && mark.id == sight.id && mark.life != sight.life; });
	const tile_pos dir_heading = heading_of_dir(sight.dir);
	const bool has_dir = dir_heading.x != 0 || dir_heading.y != 0;
	auto mark = std::find_if(m_marks.begin(), m_marks.end(), [&](const threat_mark& known) { return known.map == map && known.id == sight.id; });
	if (mark == m_marks.end())
	{
		threat_mark added;
		added.id = sight.id;
		added.life = sight.life;
		added.map = std::string(map);
		added.tile = added.previous = sight.tile;
		added.heading = dir_heading;
		added.first_seen_ms = now;
		added.last_step_ms = has_dir ? now : 0;
		m_marks.push_back(std::move(added));
		mark = m_marks.end() - 1;
	}
	else if (mark->tile != sight.tile)
	{
		mark->heading = has_dir ? dir_heading : heading_of_step(mark->tile, sight.tile);
		mark->previous = mark->tile;
		mark->tile = sight.tile;
		mark->last_step_ms = now;
	}
	else if (sight.step_ms <= 0 || now - mark->last_step_ms > rules.standing_steps * sight.step_ms)
	{
		mark->heading = {};
	}
	mark->config_id = sight.config_id;
	mark->last_seen_ms = now;
	mark->step_ms = sight.step_ms;
	mark->reach = sight.reach;
	mark->lethal = sight.judged.lethal;
	mark->gated = sight.judged.gated;
	mark->closing_steps = sight.closing_steps;
}

void threat_memory::feed(std::string_view map, const world_view& view, const game_data& data,
	const std::function<threat_judgement(int config_id)>& judge, const risk_settings& rules, bot_time now)
{
	for (const seen_entity* npc : view.npcs())
	{
		const npc_info* info = npc->config_id >= 0 ? data.npc(npc->config_id) : nullptr;
		if (info && info->exp_max > 0 && info->hp_max > 0) observe(map, sight_of(*npc, *info, judge(npc->config_id)), now, rules);
	}
	std::erase_if(m_marks, [&](const threat_mark& mark) { return mark.map == map && view.lives_of(mark.id) > mark.life; });
	if (map != m_fed_map)
	{
		m_fed_map = std::string(map);
		m_fed_since_ms = now;   // a new map's view fills over the first refreshes: nothing is missed before it has
	}
	else if (reached(now, m_fed_since_ms + rules.exit_sight_ms))
	{
		// Should be in view but is not: it left or died unseen (HH-0791), so its prediction holds no one
		const tile_pos self = view.self();
		std::erase_if(m_marks, [&](const threat_mark& mark)
		{
			return mark.map == map && !view.find(mark.id) && in_sight(predicted_tile(mark, now, mark.step_ms, rules.predict_max_steps), self);
		});
	}
	forget(rules, now);
}

bool in_sight(tile_pos tile, tile_pos self)
{
	namespace view = hb::shared::view;
	return std::abs(tile.x - self.x) < view::RangeX && std::abs(tile.y - self.y) < view::RangeY;
}

void threat_memory::forget(const risk_settings& rules, bot_time now)
{
	const bot_time memory_ms = static_cast<bot_time>(rules.sight_memory_seconds) * 1000;
	std::erase_if(m_marks, [&](const threat_mark& mark) { return reached(now, mark.last_seen_ms + memory_ms); });
	const std::size_t cap = static_cast<std::size_t>(std::max(rules.max_marks, 1));
	while (m_marks.size() > cap)
	{
		m_marks.erase(std::min_element(m_marks.begin(), m_marks.end(), [](const threat_mark& a, const threat_mark& b)
		{
			return a.lethal != b.lethal ? !a.lethal : a.last_seen_ms < b.last_seen_ms;
		}));
	}
}

const threat_mark* threat_memory::find(std::string_view map, std::uint16_t id) const
{
	const auto found = std::find_if(m_marks.begin(), m_marks.end(), [&](const threat_mark& mark) { return mark.map == map && mark.id == id; });
	return found != m_marks.end() ? &*found : nullptr;
}

std::vector<tile_pos> threat_memory::predicted_lethal(std::string_view map, bot_time now, int max_steps, bool gate_dropped) const
{
	std::vector<tile_pos> tiles;
	for (const threat_mark& mark : m_marks)
	{
		if (counts(mark, gate_dropped) && mark.map == map) tiles.push_back(predicted_tile(mark, now, mark.step_ms, max_steps));
	}
	return tiles;
}

const threat_mark* threat_memory::contact_before(std::string_view map, tile_pos tile, bot_time now, double seconds, std::uint16_t except_id,
	int max_steps, bool gate_dropped) const
{
	for (const threat_mark& mark : m_marks)
	{
		if (!counts(mark, gate_dropped) || mark.map != map || mark.id == except_id) continue;
		const auto eta = contact_eta(mark, tile, now, mark.step_ms, mark.reach, max_steps);
		if (eta && *eta < seconds) return &mark;
	}
	return nullptr;
}

const threat_mark* threat_memory::closes_on_prey(std::string_view map, tile_pos tile, std::uint16_t prey_id, bot_time now, double fight_seconds,
	const risk_settings& rules, bool gate_dropped) const
{
	return contact_before(map, tile, now, fight_seconds + rules.contact_margin_seconds, prey_id, rules.predict_max_steps, gate_dropped);
}

std::vector<leg_shun> lethal_leg_shuns(const threat_memory& memory, std::string_view map, const game_data& data, tile_pos self, int cap,
	const std::function<bool(std::uint16_t id)>& in_view, const risk_settings& rules, bot_time now)
{
	std::vector<leg_shun> shun;
	for (const threat_mark& mark : memory.marks())
	{
		const npc_info* info = mark.lethal && mark.map == map ? data.npc(mark.config_id) : nullptr;
		if (!info || info->target_search_range <= 0) continue;
		const tile_pos ahead = predicted_tile(mark, now, mark.step_ms, rules.predict_max_steps);
		if (ahead == mark.tile && in_view(mark.id)) continue;   // shunned_monsters counts it where it stands
		const int radius = std::min(info->target_search_range, cap);
		if (chebyshev(ahead, self) > radius) shun.push_back({ahead, radius});
	}
	return shun;
}

std::string_view exit_way_name(exit_way way)
{
	switch (way)
	{
	case exit_way::recall: return "recall";
	case exit_way::door:   return "door";
	case exit_way::walk:   return "walk";
	}
	return "walk";
}

exit_plan plan_exit(const exit_options& options)
{
	const double step_seconds = options.run_step_ms / 1000.0;
	std::optional<exit_plan> best;
	if (options.recall)
	{
		best = exit_plan{exit_way::recall, 0, (std::max<bot_time>(options.lock_left_ms, 0) + options.read_ms) / 1000.0};
	}
	if (options.door_tiles)
	{
		const exit_plan door{exit_way::door, *options.door_tiles, *options.door_tiles * step_seconds};
		if (!best || door.exit_seconds < best->exit_seconds) best = door;
	}
	return best ? *best : exit_plan{exit_way::walk, 0, options.walk_tiles * step_seconds};
}

double mark_damage_rate(const npc_info& npc, const monster_stats* learned, int samples)
{
	const double hit = learned && learned->samples >= samples && learned->damage_per_hit > 0.0 ? learned->damage_per_hit
		: (npc.min_damage + npc.max_damage) / 2.0;
	return hit * monster_hit_chance * 1000.0 / std::max(npc.action_time, 1);
}

std::vector<exit_threat> exit_threats(const threat_memory& memory, std::string_view map, tile_pos self, std::optional<tile_pos> exit_tile,
	bot_time now, const risk_settings& rules, bool gate_dropped, const std::function<double(const threat_mark&)>& damage_rate)
{
	constexpr double never = std::numeric_limits<double>::infinity();
	const bot_time sight_ms = std::max(rules.exit_sight_ms, 1);
	std::vector<exit_threat> threats;
	for (const threat_mark& mark : memory.marks())
	{
		const bot_time age = std::max<bot_time>(now - mark.last_seen_ms, 0);
		if (!counts(mark, gate_dropped) || mark.map != map || age >= 2 * sight_ms) continue;
		const auto eta = contact_eta(mark, self, now, mark.step_ms, mark.reach, rules.predict_max_steps);
		const auto eta_exit = exit_tile ? contact_eta(mark, *exit_tile, now, mark.step_ms, mark.reach, rules.predict_max_steps) : eta;
		if (!eta && !eta_exit) continue;
		const double confidence = age <= sight_ms ? 1.0 : 1.0 - static_cast<double>(age - sight_ms) / sight_ms;
		threats.push_back({mark.id, mark.config_id, eta.value_or(never), eta_exit.value_or(never), damage_rate(mark) * confidence, confidence});
	}
	return threats;
}

exit_verdict exit_check(int hp, const std::vector<exit_threat>& threats, const exit_plan& plan, const risk_settings& rules)
{
	exit_verdict verdict;
	double rate = 0.0;
	double worst = 0.0;
	for (const exit_threat& threat : threats)
	{
		// In reach of the bot or of where it runs before it is out
		const double contact = std::min(threat.eta, threat.eta_exit);
		if (contact >= plan.exit_seconds) continue;
		rate += threat.damage_rate;
		const double damage = threat.damage_rate * (plan.exit_seconds - contact);
		verdict.run_damage += damage;
		if (damage > worst)
		{
			worst = damage;
			verdict.mark = threat.id;
		}
	}
	verdict.margin = rate > 0.0 ? std::max(hp, 0) / rate - plan.exit_seconds : std::numeric_limits<double>::infinity();
	if (verdict.run_damage > 0.0 && hp < rules.exit_hp_reserve * verdict.run_damage)
	{
		verdict.leave = true;
		verdict.why = "exit unsafe";
		return verdict;
	}
	if (plan.way == exit_way::walk) return verdict;
	const double horizon = plan.exit_seconds + rules.contact_margin_seconds;
	for (const exit_threat& threat : threats)
	{
		// Only a mark seen now: a faded prediction is no contact to run from
		if (threat.confidence < 1.0 || threat.eta >= horizon) continue;
		verdict.leave = true;
		verdict.why = "contact coming";
		verdict.mark = threat.id;
		return verdict;
	}
	return verdict;
}

bool reads_leaving_recall(bool risk_leave, int depth, const travel_settings& travel)
{
	return risk_leave || (travel.deep_recall_on_leave && depth > travel.deep_free_doors);
}

void exit_cool_offs::note(std::string_view map, bot_time now, const risk_settings& rules)
{
	note_for(map, now, static_cast<bot_time>(rules.exit_cool_off_seconds) * 1000);
}

void exit_cool_offs::note_for(std::string_view key, bot_time now, bot_time cool_ms)
{
	std::erase_if(m_until, [&](const auto& entry) { return entry.first == key || reached(now, entry.second); });
	m_until.emplace_back(std::string(key), now + cool_ms);
}

bool exit_cool_offs::cooling(std::string_view map, bot_time now) const
{
	return std::ranges::any_of(m_until, [&](const auto& entry) { return entry.first == map && !reached(now, entry.second); });
}

} // namespace hb::bot_host
