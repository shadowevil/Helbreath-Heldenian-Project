// bot_navigator.cpp: one bot's walking and doors. Protocol notes: bot_navigator.h.

#include "bot_navigator.h"
#include "bot_clock.h"
#include "bot_log_channels.h"
#include "bot_perf.h"
#include "bot_reports.h"
#include "entity/action_id.h"
#include "game/action/action_result.h"
#include "game/action/action_timing.h"
#include "game/action/attack_reach.h"
#include "game/direction_helpers.h"
#include "log.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <string_view>

namespace hb::bot_host
{

namespace net = hb::shared::net;
namespace action = hb::shared::action;
namespace dir = hb::shared::direction;

// The step floors (action_timing.h honest_minimum_ms): walk 532 ms (frozen 661), run 296 ms (frozen 364); step_interval reads them
static_assert(action::honest_minimum_ms(action::Type::Move, 0, false, false) == 532 && action::honest_minimum_ms(action::Type::Move, 0, false, true) == 661
	&& action::honest_minimum_ms(action::Type::Run, 0, false, false) == 296 && action::honest_minimum_ms(action::Type::Run, 0, false, true) == 364,
	"the server's step timing changed: check the walk and run pacing");
// The shortest swing (attack delay 0) and pickup an honest client makes (action_timing.h honest_minimum_ms): 624 and 300 ms
constexpr bot_time honest_swing_ms = action::honest_minimum_ms(action::Type::Attack, 0, false, false);
constexpr bot_time honest_pickup_ms = action::honest_minimum_ms(action::Type::GetItem, 0, false, false);
static_assert(honest_swing_ms == 624 && honest_pickup_ms == 300, "the server's swing or pickup timing changed: check the hunt's pacing");
constexpr bot_time motion_reply_timeout_ms = 5000;
constexpr bot_time teleport_auth_timeout_ms = 5000;
constexpr bot_time teleport_delay_ms = 150;          // the client's fade before RequestTeleport (teleport_manager.cpp)
constexpr bot_time arrival_timeout_ms = 15000;
constexpr bot_time entity_block_ms = 2500;           // how long a blocked_entity tile is avoided
constexpr bot_time too_fast_min_wait_ms = 600;
constexpr bot_time other_reject_wait_ms = 1000;      // held, invalid, knockback: back off before trying again
constexpr bot_time no_path_retry_ms = 1000;
constexpr int max_consecutive_rejects = 20;
constexpr int max_consecutive_too_fast = 5;               // the server disconnects past 10 in a clump (action_state.h disconnect_level_ms)
constexpr std::string_view cancelled_reason = "cancelled";

/// <summary>The direction (1..8) of a one-tile step, 0 when the tiles are not neighbours.</summary>
static int step_direction(tile_pos from, tile_pos to)
{
	for (int d = dir::north; d <= dir::northwest; ++d)
	{
		if (from.x + dir::OffsetX[d] == to.x && from.y + dir::OffsetY[d] == to.y) return d;
	}
	return 0;
}

static bool is_neighbour(tile_pos from, tile_pos to)
{
	return step_direction(from, to) != 0;
}

std::string_view navigator::motion_kind_name(motion_kind kind)
{
	switch (kind)
	{
	case motion_kind::step:   return "step";
	case motion_kind::swing:  return "swing";
	case motion_kind::pickup: return "pickup";
	case motion_kind::precast: return "precast";
	}
	return "motion";
}

/// <summary>The direction (1..8) from one tile toward another at any distance; 0 for the same tile.</summary>
static int facing_direction(tile_pos from, tile_pos to)
{
	const auto sign = [](int value) { return (value > 0) - (value < 0); };
	return step_direction(from, {from.x + sign(to.x - from.x), from.y + sign(to.y - from.y)});
}

int motion_stats::rejected_total() const
{
	int total = 0;
	for (const int count : rejected) total += count;
	return total;
}

std::string motion_stats::rejected_text() const
{
	std::string text;
	for (std::size_t reason = 0; reason < rejected.size(); ++reason)
	{
		if (rejected[reason] == 0) continue;
		if (!text.empty()) text += ", ";
		text += std::format("{} {}", action::to_string(static_cast<action::motion_reject::type>(reason)), rejected[reason]);
	}
	return text.empty() ? "none" : text;
}

navigator::navigator(const navigation_world& world, const navigator_settings& settings, gait_chooser gait, std::string owner, send_function send,
	body_function body, wits mind, std::uint32_t mistake_seed)
	: m_world(world)
	, m_settings(settings)
	, m_gait(std::move(gait))
	, m_owner(std::move(owner))
	, m_send(std::move(send))
	, m_body(std::move(body))
	, m_mind(mind)
	, m_mistake_random(mistake_seed)
	, m_failed_goals(settings.failed_goal_memory_ms)
	, m_hazard_goals(settings.hazard_refusal_ms)
{
}

std::optional<tile_pos> detour_waypoint(const map_grid& grid, tile_pos from, tile_pos goal, int length, const detour_shape& shape,
	const tile_filter& avoid, std::mt19937& random)
{
	constexpr double radians_per_degree = std::numbers::pi / 180.0;
	const double heading = std::atan2(static_cast<double>(goal.y - from.y), static_cast<double>(goal.x - from.x));
	const double low = std::clamp(shape.min_degrees, 0.0, 180.0);
	std::uniform_real_distribution<double> turn(low * radians_per_degree, std::clamp(shape.max_degrees, low, 180.0) * radians_per_degree);
	std::bernoulli_distribution left(std::clamp(shape.left_chance, 0.0, 1.0));
	for (int attempt = 0; attempt < shape.tries; ++attempt)
	{
		const double angle = heading + (left(random) ? turn(random) : -turn(random));
		const tile_pos tile{from.x + static_cast<int>(std::lround(length * std::cos(angle))), from.y + static_cast<int>(std::lround(length * std::sin(angle)))};
		if (tile == from || !grid.walkable(tile.x, tile.y) || grid.teleport_tile(tile.x, tile.y) || (avoid && avoid(tile.x, tile.y))) continue;
		if (grid.statically_reachable(from, tile)) return tile;
	}
	return std::nullopt;
}

std::vector<danger_zone> zones_to_round(const std::vector<danger_zone>& zones, std::string_view map, tile_pos start, std::span<const tile_pos> goals)
{
	std::vector<danger_zone> kept;
	for (const danger_zone& zone : zones)
	{
		if (zone.map != map || zone.contains(map, start)) continue;
		if (std::any_of(goals.begin(), goals.end(), [&](tile_pos goal) { return zone.contains(map, goal); })) continue;
		kept.push_back(zone);
	}
	return kept;
}

route_round plan_round(path_finder& finder, const map_grid& grid, std::string_view map, tile_pos start, std::span<const tile_pos> goals,
	const tile_filter& blocked, const std::vector<danger_zone>& zones, const std::vector<tile_pos>& plain, const route_shun_rules& rules)
{
	route_round result;
	result.zones = zones_to_round(zones, map, start, goals);
	const std::vector<danger_zone>& round = result.zones;
	result.crossed = std::any_of(plain.begin(), plain.end(), [&](tile_pos tile) { return in_danger(round, map, tile); });
	if (!result.crossed) return result;
	const tile_filter shunned = [&](int x, int y) { return (blocked && blocked(x, y)) || in_danger(round, map, {x, y}); };
	const double longest = round_longest(plain.size(), rules);
	auto steps = finder.find(grid, start, goals, shunned, round_cap(longest, rules));
	if (steps && !steps->empty() && static_cast<double>(steps->size()) <= longest) result.steps = std::move(steps);
	return result;
}

int start_tier_for(int remembered)
{
	return std::clamp(remembered, 0, 1);
}

bool dropped_in_tier(const danger_zone& zone, int tier)
{
	return (tier >= 1 && zone.kind == zone_kind::sighting) || (tier >= 2 && zone.kind == zone_kind::death);
}

route_round plan_round_tiers(path_finder& finder, const map_grid& grid, std::string_view map, tile_pos start, std::span<const tile_pos> goals,
	const tile_filter& blocked, const std::vector<danger_zone>& zones, const std::vector<tile_pos>& plain, const route_shun_rules& rules,
	bool drop_tiers, int first_tier)
{
	first_tier = drop_tiers ? std::clamp(first_tier, 0, 2) : 0;
	std::vector<danger_zone> kept = zones;
	std::erase_if(kept, [first_tier](const danger_zone& zone) { return dropped_in_tier(zone, first_tier); });
	route_round round = plan_round(finder, grid, map, start, goals, blocked, kept, plain, rules);
	round.tier = first_tier;
	int searches = round.crossed ? 1 : 0;
	for (int tier = first_tier + 1; drop_tiers && tier <= 2 && round.crossed && !round.steps; ++tier)
	{
		const std::size_t before = kept.size();
		std::erase_if(kept, [tier](const danger_zone& zone) { return dropped_in_tier(zone, tier); });
		if (kept.size() == before) continue;   // nothing of that kind to drop
		round = plan_round(finder, grid, map, start, goals, blocked, kept, plain, rules);
		round.tier = tier;
		if (round.crossed) ++searches;
	}
	// No tier rounds (or the last left plain clear only by dropping what walled it in): a failure, remembered by the caller as one
	if (!round.steps && searches > 0) round.crossed = true;
	round.searches = searches;
	return round;
}

double round_longest(std::size_t plain_steps, const route_shun_rules& rules)
{
	return static_cast<double>(plain_steps) * rules.max_stretch + rules.slack_tiles;
}

std::size_t round_cap(double longest, const route_shun_rules& rules)
{
	return std::min(rules.expansions, static_cast<std::size_t>(std::max(rules.area_factor * longest * longest, 1.0)));
}

/// <summary>A fingerprint of a set of zones (FNV-1a over their maps and corners): the same areas set again, after a door that cleared them,
/// keep the version a failure was remembered under. lasting_only leaves out the sightings (which move every second), so a remembered
/// failure or tier outlasts them.</summary>
static std::uint32_t zones_version(const std::vector<danger_zone>& zones, bool lasting_only)
{
	std::uint32_t hash = 2166136261u;
	const auto mix = [&hash](std::uint32_t value)
	{
		for (int shift = 0; shift < 32; shift += 8)
		{
			hash ^= (value >> shift) & 0xffu;
			hash *= 16777619u;
		}
	};
	for (const danger_zone& zone : zones)
	{
		if (lasting_only && zone.kind == zone_kind::sighting) continue;
		for (const char letter : zone.map) mix(static_cast<unsigned char>(letter));
		for (const int value : {zone.x0, zone.y0, zone.x1, zone.y1, zone.npc_config_id, static_cast<int>(zone.kind)}) mix(static_cast<std::uint32_t>(value));
	}
	return hash;
}

void navigator::set_route_dangers(std::vector<danger_zone> zones, const route_shun_rules& rules)
{
	m_route_version = zones_version(zones, false);
	m_failure_version = zones_version(zones, true);
	m_route_dangers = std::move(zones);
	m_route_rules = rules;
}

bool navigator::enters_round_zone(tile_pos next)
{
	if (m_round_failed || m_route_dangers.empty()) return false;
	if (m_round_version != m_route_version)
	{
		// The kinds of zone the walk dropped to find its way round stay dropped (plan_round_tiers): a moved sighting does not wall it in again
		std::vector<danger_zone> kept = m_route_dangers;
		std::erase_if(kept, [this](const danger_zone& zone) { return dropped_in_tier(zone, m_round_tier); });
		m_round_zones = zones_to_round(kept, m_map_name, m_pos, m_goals);
		m_round_version = m_route_version;
		m_path_rounded = false;   // planned round other zones
	}
	return in_danger(m_round_zones, m_map_name, next);
}

void navigator::round_route_dangers(std::optional<std::vector<tile_pos>>& steps, const tile_filter& blocked, bot_time now)
{
	m_path_rounded = false;
	if (!steps || steps->empty() || m_route_dangers.empty() || m_round_failed) return;
	std::erase_if(m_round_failures, [now](const round_failure& failure) { return reached(now, failure.until_ms); });
	const tile_pos goal = m_goals.front();
	// What a walk to this goal round these lasting areas found lately: no way round (walk plain), or the tier that rounded (start there)
	const auto remembered = std::find_if(m_round_failures.begin(), m_round_failures.end(), [&](const round_failure& failure)
	{
		return failure.map == m_map_name && failure.goal == goal && failure.version == m_failure_version;
	});
	if (remembered != m_round_failures.end() && remembered->tier < 0)
	{
		m_round_failed = true;
		return;
	}
	const int first_tier = remembered != m_round_failures.end() ? start_tier_for(remembered->tier) : 0;
	route_round round = plan_round_tiers(m_world.finder, *m_grid, m_map_name, m_pos, m_goals, blocked, m_route_dangers, *steps, m_route_rules,
		m_route_rules.drop_tiers, first_tier);
	if (round.steps && round.tier > 0)
	{
		if (remembered == m_round_failures.end()) m_round_failures.push_back({m_map_name, goal, m_failure_version, now + m_route_rules.fail_memory_ms, round.tier});
		else remembered->tier = round.tier;   // the deaths rounded again once the sightings that walled them in were gone
	}
	m_round_searches += static_cast<std::size_t>(round.searches);
	if (round.tier > 0 && round.steps)
	{
		hb::logger::debug<hb::log_channel::sessions>("{}: rounds the route dangers from ({},{}) to ({},{}) without {}", m_owner, m_pos.x, m_pos.y,
			goal.x, goal.y, round.tier == 1 ? "the sightings" : "the sightings and deaths");
	}
	m_round_zones = std::move(round.zones);
	m_round_version = m_route_version;
	m_round_tier = round.tier;
	if (round.steps)
	{
		m_round_plain_steps = steps->size();
		m_round_steps_at = m_task_stats.steps_confirmed;
		steps = std::move(round.steps);
		m_path_rounded = true;
	}
	else if (round.crossed)
	{
		m_round_failed = true;
		if (remembered != m_round_failures.end()) m_round_failures.erase(remembered);   // the tier it remembered rounds no more
		m_round_failures.push_back({m_map_name, goal, m_failure_version, now + m_route_rules.fail_memory_ms, -1});
		hb::logger::debug<hb::log_channel::sessions>("{}: no way round the route dangers from ({},{}) to ({},{}) within the rules; the shortest way",
			m_owner, m_pos.x, m_pos.y, goal.x, goal.y);
	}
}

gait_body navigator::body() const
{
	return m_body ? m_body() : gait_body{};
}

bot_time navigator::step_interval(gait step_gait, bool frozen) const
{
	const bool run = step_gait == gait::run;
	const bot_time floor = action::honest_minimum_ms(run ? action::Type::Run : action::Type::Move, 0, false, frozen);
	return std::max(run ? m_settings.run_step_interval_ms : m_settings.step_interval_ms, floor);
}

bool navigator::goal_failed_recently(tile_pos tile) const
{
	const bot_time now = now_ms();
	return m_failed_goals.contains(m_map_name, tile, now) || m_hazard_goals.contains(m_map_name, tile, now) || in_hazard(m_hazards, tile);
}

void navigator::refuse_goals()
{
	if (m_status != task_status::running || (m_kind != task_kind::walk && m_kind != task_kind::door)) return;
	const std::vector<tile_pos> ahead(m_path.begin() + static_cast<std::ptrdiff_t>(std::min(m_path_next, m_path.size())), m_path.end());
	if (!refuses_after_step_aside(m_hazards, m_pos, ahead, m_path_shuns_hazards)) return;
	const bot_time now = now_ms();
	for (const tile_pos goal : m_goals) m_hazard_goals.remember(m_map_name, goal, now);
}

void navigator::count(int motion_stats::* field)
{
	++(m_task_stats.*field);
	++(m_total_stats.*field);
}

bool navigator::walk_to(const std::string& map, int x, int y, travel_pace pace, tile_filter avoid, bool quiet_unreachable)
{
	// Refused quietly before the task starts, so a walk already running is left alone: the failure that put the goal here was
	// logged, and a caller may ask again every tick
	const std::string goal_map = lowercase_map_name(map);
	if (m_failed_goals.contains(goal_map, {x, y}, now_ms()) || m_hazard_goals.contains(goal_map, {x, y}, now_ms())) return false;
	// Inside a hostile unit's zone (HH-0695), unless the bot stands in one already: a flight with no tile outside may still gain ground
	if (goal_map == m_map_name && in_hazard(m_hazards, {x, y}) && !in_hazard(m_hazards, m_pos)) return false;
	if (!start_task(task_kind::walk, pace)) return false;
	m_goals = {{x, y}};
	m_detour_avoid = std::move(avoid);
	m_quiet_unreachable = quiet_unreachable;
	if (!m_grid || goal_map != m_map_name)
	{
		finish(task_status::failed, std::format("the bot is on {}, not {}", m_map_name, map));
		return false;
	}
	if (!m_grid->walkable(x, y))
	{
		finish(task_status::failed, "the tile cannot be walked on");
		return false;
	}
	if (!check_reachable()) return false;
	log_start();
	return true;
}

bool navigator::go_through_door(const std::string& dest_map, travel_pace pace)
{
	const std::string dest = lowercase_map_name(dest_map);
	return start_door(dest, m_world.world.door_tiles(m_map_name, dest), 0, pace);
}

bool navigator::go_through_map_door(const std::vector<tile_pos>& doorway, std::uint32_t landing_region, travel_pace pace)
{
	return start_door(m_map_name, doorway, landing_region, pace);
}

bool navigator::start_door(std::string dest_map, const std::vector<tile_pos>& doorway, std::uint32_t landing_region, travel_pace pace)
{
	if (!start_task(task_kind::door, pace)) return false;
	m_dest_map = std::move(dest_map);
	m_landing_region = landing_region;
	m_door_phase = door_phase::walking;
	if (!m_grid)
	{
		finish(task_status::failed, std::format("no tile map for {}", m_map_name));
		return false;
	}
	for (const tile_pos tile : doorway)
	{
		if (m_grid->walkable(tile.x, tile.y)) m_goals.push_back(tile);
	}
	if (m_goals.empty())
	{
		finish(task_status::failed, std::format("{} has no door to {}", m_map_name, door_target()));
		return false;
	}
	const bot_time now = now_ms();
	std::erase_if(m_goals, [this, now](tile_pos tile) { return m_hazard_goals.contains(m_map_name, tile, now); });
	drop_hazard_goals(m_goals, m_hazards);
	if (m_goals.empty())
	{
		m_failed_by_hazard = true;
		finish(task_status::failed, std::format("a hostile unit holds every door of {} to {}", m_map_name, door_target()));
		return false;
	}
	if (!check_reachable()) return false;
	log_start();
	return true;
}

bool navigator::check_reachable()
{
	const auto unreachable = [this](tile_pos goal) { return !m_grid->statically_reachable(m_pos, goal); };
	const tile_pos first = m_goals.front();   // a walk's one goal (both callers give at least one)
	std::erase_if(m_goals, unreachable);
	if (!m_goals.empty()) return true;
	if (m_kind == task_kind::walk) m_failed_goals.remember(m_map_name, first, m_task_started_ms);
	m_quiet_failure = m_kind == task_kind::walk && m_quiet_unreachable;
	finish(task_status::failed, std::format("no goal can be reached from ({},{}) over the terrain", m_pos.x, m_pos.y));
	return false;
}

void navigator::cancel()
{
	if (m_status == task_status::running) finish(task_status::failed, std::string(cancelled_reason));
}

bool navigator::busy() const
{
	return m_pending || m_teleport_in_flight;
}

bool navigator::motion_ready(bot_time now) const
{
	return m_grid && !busy() && reached(now, m_next_step_ms);
}

std::size_t navigator::steps_left() const
{
	if (m_status != task_status::running || m_path_next >= m_path.size()) return 0;
	if (m_kind == task_kind::door && m_door_phase != door_phase::walking) return 0;
	return m_path.size() - m_path_next;
}

bool navigator::can_hold_steps() const
{
	if (m_status != task_status::running || !m_grid) return false;
	const travel_pace pace = m_gait.pace();
	if (pace == travel_pace::flee || pace == travel_pace::sneak) return false;
	return m_kind == task_kind::walk || (m_kind == task_kind::door && m_door_phase == door_phase::walking);
}

bool navigator::hold_steps(bool hold)
{
	m_steps_held = hold && can_hold_steps();
	return m_steps_held;
}

motion_result navigator::prepare_motion(bot_time now)
{
	if (!m_grid) return motion_result::no_map;
	if (busy()) return motion_result::busy;
	if (!reached(now, m_next_step_ms)) return motion_result::not_ready;
	if (m_steps_held) return motion_result::sent;   // the owner holds the task still for this motion
	if (m_status == task_status::running && m_kind == task_kind::walk) cancel();
	return m_status == task_status::running ? motion_result::busy : motion_result::sent;   // a door task is never cut short
}

motion_result navigator::attack(std::uint16_t target_id, tile_pos target, bot_time interval_ms, int attack_type)
{
	const bot_time now = now_ms();
	const motion_result ready = prepare_motion(now);
	if (ready != motion_result::sent) return ready;
	const int dir = facing_direction(m_pos, target);

	hb::net::PacketCommandMotionAttack request{};
	request.base.header.msg_id = net::MsgId::CommandMotion;
	request.base.header.msg_type = static_cast<std::uint16_t>(action::Type::Attack);
	request.base.seq = m_next_seq++;
	request.base.x = static_cast<std::int16_t>(m_pos.x);
	request.base.y = static_cast<std::int16_t>(m_pos.y);
	request.base.dir = static_cast<std::uint8_t>(dir != 0 ? dir : m_dir);
	request.base.time_ms = wire_ms(now);
	request.target_x = static_cast<std::int16_t>(target.x);
	request.target_y = static_cast<std::int16_t>(target.y);
	request.attack_type = static_cast<std::int16_t>(attack_type);
	request.target_id = target_id;
	m_send(&request, sizeof(request));

	if (dir != 0) m_dir = dir;
	note_sent(motion_kind::swing, request.base.seq, target, now, std::max(interval_ms, honest_swing_ms));
	m_last_attack_ms = now;
	count(&motion_stats::swings_sent);
	return motion_result::sent;
}

motion_result navigator::pick_up(bot_time interval_ms)
{
	const bot_time now = now_ms();
	const motion_result ready = prepare_motion(now);
	if (ready != motion_result::sent) return ready;

	hb::net::PacketCommandMotion request{};
	request.base.header.msg_id = net::MsgId::CommandMotion;
	request.base.header.msg_type = static_cast<std::uint16_t>(action::Type::GetItem);
	request.base.seq = m_next_seq++;
	request.base.x = static_cast<std::int16_t>(m_pos.x);
	request.base.y = static_cast<std::int16_t>(m_pos.y);
	request.base.dir = static_cast<std::uint8_t>(m_dir);   // the server refuses a GetItem without a direction (item_manager.cpp)
	request.base.time_ms = wire_ms(now);
	m_send(&request, sizeof(request));

	note_sent(motion_kind::pickup, request.base.seq, m_pos, now, std::max(interval_ms, honest_pickup_ms));
	count(&motion_stats::pickups_sent);
	return motion_result::sent;
}

motion_result navigator::precast(int magic_id, tile_pos aim)
{
	const bot_time now = now_ms();
	const motion_result ready = prepare_motion(now);
	if (ready != motion_result::sent) return ready;
	const int dir = facing_direction(m_pos, aim);

	hb::net::PacketCommandMotionMagic request{};
	request.base.header.msg_id = net::MsgId::CommandMotion;
	request.base.header.msg_type = static_cast<std::uint16_t>(action::Type::Magic);
	request.base.seq = m_next_seq++;
	request.base.x = static_cast<std::int16_t>(m_pos.x);
	request.base.y = static_cast<std::int16_t>(m_pos.y);
	request.base.dir = static_cast<std::uint8_t>(dir != 0 ? dir : m_dir);   // 1..8: the server refuses a Magic motion without one
	request.base.time_ms = wire_ms(now);
	request.magic_type = static_cast<std::int16_t>(magic_id);
	m_send(&request, sizeof(request));

	if (dir != 0) m_dir = dir;
	note_sent(motion_kind::precast, request.base.seq, m_pos, now, cast_frames_ms());
	m_precast_sent = {magic_id, m_pos, m_map_name, now, 0};
	count(&motion_stats::precasts_sent);
	return motion_result::sent;
}

bot_time navigator::cast_frames_ms() const
{
	// fixed: the server's honest minimum for the cast (action_timing.h; never the 100-mastery frames, so it is never early)
	return action::honest_minimum_ms(action::Type::Magic, 0, false, body().frozen);
}

void navigator::note_sent(motion_kind kind, std::uint16_t seq, tile_pos target, bot_time now, bot_time interval_ms)
{
	// Any motion but a turn ends the targeting a precast opened (action_state.h): a new motion uses it up
	m_precast.reset();
	if (kind != motion_kind::precast) m_precast_sent.reset();
	m_pending = true;
	m_pending_kind = kind;
	m_pending_seq = seq;
	m_pending_target = target;
	m_pending_sent_ms = now;
	m_pending_sent_at = std::chrono::steady_clock::now();
	m_next_step_ms = now + interval_ms;
	if (kind != motion_kind::step) m_last_action_ms = now;   // a step counts once it is confirmed (on_move_confirm)
}

void navigator::note_reply_time(bool refused) const
{
	perf_kind kind = perf_kind::step;
	switch (m_pending_kind)
	{
	case motion_kind::step:    kind = perf_kind::step; break;
	case motion_kind::swing:   kind = perf_kind::swing; break;
	case motion_kind::pickup:  kind = perf_kind::pickup; break;
	case motion_kind::precast: kind = perf_kind::precast; break;
	}
	perf().note_reply(kind, std::chrono::steady_clock::now() - m_pending_sent_at, refused);
}

bool navigator::start_task(task_kind kind, travel_pace pace)
{
	if (m_teleport_in_flight)
	{
		// Neither a second auth nor a step may go out before the server answers this one
		if (m_status != task_status::running)
		{
			m_status = task_status::failed;
			m_failure = "teleport in flight";
		}
		return false;
	}
	m_kind = kind;
	++m_task_serial;
	m_steps_held = false;
	m_failed_by_hazard = false;
	m_fail_without_first_step = false;
	m_gait.start_task(pace);
	m_status = task_status::running;
	m_failure.clear();
	m_goals.clear();
	m_detour_avoid = nullptr;
	m_round_failed = false;
	m_round_zones.clear();
	m_round_version.reset();
	m_round_tier = 0;
	m_path_rounded = false;
	m_quiet_unreachable = false;
	m_quiet_failure = false;
	m_dest_map.clear();
	m_landing_region = 0;
	m_path.clear();
	m_path_next = 0;
	m_task_started_ms = now_ms();
	m_phase_since_ms = m_task_started_ms;
	m_retry_at_ms = m_task_started_ms;
	m_failed_plans = 0;
	m_consecutive_rejects = 0;
	m_consecutive_too_fast = 0;
	m_task_stats = {};
	return true;
}

void navigator::log_start() const
{
	hb::logger::log<hb::log_channel::sessions>("{}: {} from {} ({},{}), {}", m_owner, task_text(), m_map_name, m_pos.x, m_pos.y,
		pace_name(m_gait.pace()));
}

void navigator::finish(task_status status, const std::string& why)
{
	if (m_status != task_status::running) return;
	m_status = status;
	m_steps_held = false;
	m_failure = why;
	const double seconds = static_cast<double>(now_ms() - m_task_started_ms) / 1000.0;
	const std::string outcome = status == task_status::done ? "done" : std::format("failed ({})", why);
	const auto line = std::format("{}: {}: {} in {:.1f} s at {} ({},{}); steps sent {} ({} run, {} of them walked at 0 SP), confirmed {}, refused {} ({}), "
		"plans {}, stale {}", m_owner, task_text(), outcome, seconds, m_map_name, m_pos.x, m_pos.y, m_task_stats.steps_sent, m_task_stats.runs_sent,
		m_task_stats.runs_walked, m_task_stats.steps_confirmed, m_task_stats.rejected_total(), m_task_stats.rejected_text(), m_task_stats.plans,
		m_task_stats.stale_replies);
	if (status == task_status::done || why == cancelled_reason)   // a cancel is the owner's choice, not a fault
	{
		hb::logger::log<hb::log_channel::sessions>("{}", line);
	}
	else if (m_quiet_failure)
	{
		hb::logger::debug<hb::log_channel::sessions>("{}", line);
	}
	else
	{
		hb::logger::warn<hb::log_channel::sessions>("{}", line);
	}
}

std::string navigator::task_text() const
{
	switch (m_kind)
	{
	case task_kind::walk: return m_goals.empty() ? "walk" : std::format("walk to ({},{})", m_goals.front().x, m_goals.front().y);
	case task_kind::door: return "door to " + door_target();
	case task_kind::none: break;
	}
	return "no task";
}

std::string navigator::door_target() const
{
	return m_landing_region == 0 ? m_dest_map : std::format("{} region {}", m_dest_map, m_landing_region);
}

bool navigator::landed_through_map_door(tile_pos previous) const
{
	if (m_pos == previous || !m_grid) return false;
	if (m_landing_region == 0) return true;
	const std::vector<std::uint32_t> touching = m_grid->regions_touching(m_pos);
	return std::find(touching.begin(), touching.end(), m_landing_region) != touching.end();
}

void navigator::update(bot_time now)
{
	if (m_pending && reached(now, m_pending_sent_ms + motion_reply_timeout_ms))
	{
		// The reply may still come; it is then stale. A wrong tile is corrected by the next step's bad_origin refusal.
		m_pending = false;
		const std::string why = std::format("no reply to {} {} within {} ms", motion_kind_name(m_pending_kind), m_pending_seq,
			motion_reply_timeout_ms);
		// A swing or pickup has no navigator task to fail (finish() ignores it then): log it here
		if (m_pending_kind != motion_kind::step) hb::logger::warn<hb::log_channel::sessions>("{}: {}", m_owner, why);
		note_unanswered(m_owner, motion_kind_name(m_pending_kind), std::format("{} from ({},{}) to ({},{}) on {}", motion_kind_name(m_pending_kind),
			m_pos.x, m_pos.y, m_pending_target.x, m_pending_target.y, m_map_name));
		finish(task_status::failed, why);
	}
	if (m_teleport_in_flight)
	{
		// An approval whose task was cancelled is never claimed; anything else gets init data or a refusal, else it times out
		const bool unclaimed = m_status != task_status::running && m_door_phase == door_phase::approved;
		if (unclaimed || reached(now, m_teleport_since_ms + arrival_timeout_ms))
		{
			if (!unclaimed) note_unanswered(m_owner, "teleport", std::format("took the door from {} to {}", m_map_name, m_dest_map));
			m_teleport_in_flight = false;
			finish(task_status::failed, "no answer to the teleport");
		}
	}
	if (m_status != task_status::running) return;

	if (reached(now, m_task_started_ms + m_settings.task_timeout_ms))
	{
		finish(task_status::failed, std::format("not done within {} s", m_settings.task_timeout_ms / 1000));
		return;
	}

	if (m_kind == task_kind::door)
	{
		switch (m_door_phase)
		{
		case door_phase::walking:
			break;
		case door_phase::awaiting_auth:
			if (reached(now, m_phase_since_ms + teleport_auth_timeout_ms))
			{
				note_unanswered(m_owner, "teleport_request", std::format("asked to take the door from {} to {}", m_map_name, m_dest_map));
				m_teleport_in_flight = false;
				finish(task_status::failed, "no answer to the teleport request");
			}
			return;
		case door_phase::approved:
			if (reached(now, m_phase_since_ms + teleport_delay_ms)) send_teleport(now);
			return;
		case door_phase::awaiting_arrival:
			return;   // the in-flight timeout above covers it
		}
	}
	step(now);
}

void navigator::step(bot_time now)
{
	if (m_pending || m_steps_held || !m_grid || !reached(now, m_next_step_ms) || !reached(now, m_retry_at_ms)) return;

	if (std::find(m_goals.begin(), m_goals.end(), m_pos) != m_goals.end())
	{
		if (m_kind == task_kind::door)
		{
			send_teleport_auth(now);
		}
		else
		{
			finish(task_status::done);
		}
		return;
	}

	// A path clear of the hostile units' zones is planned again when a unit moved onto its next step (HH-0695), and one whose next step
	// enters a route danger to round (HH-0773: set since it was planned, or left behind by a wrong turn)
	const bool path_usable = m_path_next < m_path.size() && is_neighbour(m_pos, m_path[m_path_next])
		&& !m_view.blocked(m_path[m_path_next].x, m_path[m_path_next].y, now)
		&& !(m_path_shuns_hazards && in_hazard(m_hazards, m_path[m_path_next]))
		&& !enters_round_zone(m_path[m_path_next]);
	if (!path_usable && !plan(now)) return;
	send_step(now, m_path[m_path_next]);
}

bool navigator::plan(bot_time now)
{
	// The goals were checked statically reachable when the task started, so a failed search means entities (or refused tiles) are in
	// the way: retries search a shorter way, enough to find a gap that opened or a way round
	const tile_filter blocked = [this, now](int x, int y) { return m_view.blocked(x, y, now); };
	const std::size_t expansions = m_failed_plans == 0 ? m_settings.plan_expansions : m_settings.retry_plan_expansions;
	// Round the hostile units' zones first (HH-0695), unless it starts in one (that walk is the way out) or every goal is in one; the
	// plain way when no path round them is found
	const bool shun = shuns_hazards(m_hazards, m_pos, m_goals);
	const tile_filter shunned = [this, now](int x, int y) { return m_view.blocked(x, y, now) || in_hazard(m_hazards, {x, y}); };
	std::optional<std::vector<tile_pos>> steps;
	// A way round the route dangers planned before (HH-0773) is planned again round the same zones alone while they stand: one search,
	// under the same cap and stretch, the shortest way taken as what is left of it then (never under the straight distance). One grown
	// past the stretch is dropped: the full plan below weighs it afresh
	if (m_path_rounded && m_round_version == m_route_version && !m_round_failed)
	{
		const tile_filter& base = shun ? shunned : blocked;
		const tile_filter rounded = [&](int x, int y) { return base(x, y) || in_danger(m_round_zones, m_map_name, {x, y}); };
		const std::size_t walked = static_cast<std::size_t>(std::max(m_task_stats.steps_confirmed - m_round_steps_at, 0));
		const tile_pos goal = m_goals.front();
		const std::size_t straight = static_cast<std::size_t>(std::max(std::abs(goal.x - m_pos.x), std::abs(goal.y - m_pos.y)));
		const double longest = round_longest(std::max(straight, m_round_plain_steps > walked ? m_round_plain_steps - walked : 0), m_route_rules);
		steps = m_world.finder.find(*m_grid, m_pos, m_goals, rounded, std::min(expansions, round_cap(longest, m_route_rules)));
		++m_round_searches;
		if (steps && static_cast<double>(steps->size()) > longest) steps.reset();
	}
	if (!steps || steps->empty())
	{
		bool round_hazards = false;
		if (shun)
		{
			steps = m_world.finder.find(*m_grid, m_pos, m_goals, shunned, expansions);
			round_hazards = steps && !steps->empty();
		}
		if (!round_hazards) steps = m_world.finder.find(*m_grid, m_pos, m_goals, blocked, expansions);
		// Round the route dangers too (HH-0773), the hazards still shunned when that way was found; the shortest way when no way round
		// is within the rules, and then no more searches round them this task, nor for that goal a while
		round_route_dangers(steps, round_hazards ? shunned : blocked, now);
	}
	// A path clear of the zones (round them, or planned before any unit was in view) is planned again when a unit steps onto it; one
	// out of a zone or through one (no way round) is walked as it is
	m_path_shuns_hazards = steps && std::none_of(steps->begin(), steps->end(), [this](tile_pos tile) { return in_hazard(m_hazards, tile); });
	if (!steps || steps->empty())
	{
		// An escape leg that has not taken its first step (HH-0697, fail_without_first_step): standing through the retries under the hits
		// killed bots, so it fails at once and the escape fights its way out (boxed in, or a free side that leads nowhere). The goal is not
		// refused: it was never the problem. Every other walk keeps its retries
		const int free = free_sides(now);
		if (m_fail_without_first_step && m_task_stats.steps_confirmed == 0)
		{
			finish(task_status::failed, std::format("no first step from ({},{}): {} of 8 sides free", m_pos.x, m_pos.y, free));
			return false;
		}
		// Players and NPCs move on: try again a little later before giving up, and then refuse this goal for a while
		if (++m_failed_plans > m_settings.no_path_tries)
		{
			if (m_kind == task_kind::walk) m_failed_goals.remember(m_map_name, m_goals.front(), now);
			finish(task_status::failed, std::format("no path from ({},{}) after {} tries, {} of 8 sides free", m_pos.x, m_pos.y, m_failed_plans,
				free));
		}
		m_retry_at_ms = now + no_path_retry_ms;
		return false;
	}
	// Now and then the first plan of a long walk takes a wrong turn (HH-0688): never a flight, an approach or a stroll
	const travel_pace pace = m_gait.pace();
	if (m_task_stats.plans == 0 && (pace == travel_pace::travel || pace == travel_pace::arrive)
		&& steps->size() > static_cast<std::size_t>(std::max(m_settings.detour_max_tiles, 1)) && m_mind.slips(m_mistake_random))
	{
		take_wrong_turn(*steps, blocked, expansions);
	}
	m_failed_plans = 0;
	m_path = std::move(*steps);
	m_path_next = 0;
	count(&motion_stats::plans);
	return true;
}

int navigator::free_sides(bot_time now) const
{
	if (!m_grid) return 0;
	int free = 0;
	for (int dy = -1; dy <= 1; ++dy)
	{
		for (int dx = -1; dx <= 1; ++dx)
		{
			const int x = m_pos.x + dx;
			const int y = m_pos.y + dy;
			if ((dx != 0 || dy != 0) && m_grid->walkable(x, y) && !m_view.blocked(x, y, now)) ++free;
		}
	}
	return free;
}

void navigator::take_wrong_turn(std::vector<tile_pos>& steps, const tile_filter& blocked, std::size_t expansions)
{
	// Off by detour_min..max_tiles for a bright bot; a new player strays up to twice as far (its mistake size)
	const int low = std::max(m_settings.detour_min_tiles, 1);
	const double size = m_mind.grow(m_settings.detour_slip_mild, m_settings.detour_slip_gross);
	const int high = static_cast<int>(std::lround(std::max(m_settings.detour_max_tiles, low) * size));
	const int length = std::uniform_int_distribution<int>(low, std::max(high, low))(m_mistake_random);
	// Never by a door's source tile, nor by a tile the caller avoids (a hunt's danger zones)
	const std::vector<teleport_row>& doors = m_world.world.teleports_from(m_map_name);
	const tile_filter avoid = [this, &doors](int x, int y)
	{
		const bool door = std::any_of(doors.begin(), doors.end(), [x, y](const teleport_row& row) { return row.src == tile_pos{x, y}; });
		return door || (m_detour_avoid && m_detour_avoid(x, y));
	};
	const auto via = detour_waypoint(*m_grid, m_pos, steps.back(), length, m_settings.detour, avoid, m_mistake_random);
	if (!via) return;
	const std::array<tile_pos, 1> via_goal{*via};
	auto out = m_world.finder.find(*m_grid, m_pos, via_goal, blocked, expansions);
	if (!out || out->empty()) return;
	auto back = m_world.finder.find(*m_grid, *via, m_goals, blocked, expansions);
	if (!back) return;
	m_mind.note(m_owner, "detour", std::format("{}: by ({},{}) on {}, {} steps instead of {}", task_text(), via->x, via->y, m_map_name,
		out->size() + back->size(), steps.size()));
	out->insert(out->end(), back->begin(), back->end());
	steps = std::move(*out);
}

void navigator::send_step(bot_time now, tile_pos next)
{
	const gait_body now_body = body();
	const gait step_gait = m_gait.choose(now_body, m_path.size() - m_path_next);

	hb::net::PacketCommandMotion request{};
	request.base.header.msg_id = net::MsgId::CommandMotion;
	request.base.header.msg_type = static_cast<std::uint16_t>(step_gait == gait::run ? action::Type::Run : action::Type::Move);
	request.base.seq = m_next_seq++;
	request.base.x = static_cast<std::int16_t>(m_pos.x);
	request.base.y = static_cast<std::int16_t>(m_pos.y);
	request.base.dir = static_cast<std::uint8_t>(step_direction(m_pos, next));
	request.base.time_ms = wire_ms(now);
	m_send(&request, sizeof(request));

	m_pending_dir = request.base.dir;
	m_pending_gait = step_gait;
	note_sent(motion_kind::step, request.base.seq, next, now, step_interval(step_gait, now_body.frozen));
	count(&motion_stats::steps_sent);
	if (step_gait == gait::run) count(&motion_stats::runs_sent);
}

void navigator::send_teleport_auth(bot_time now)
{
	hb::net::PacketRequestHeaderOnly request{};
	request.header.msg_id = net::MsgId::RequestTeleportAuth;
	request.header.msg_type = 0;
	m_send(&request, sizeof(request));
	m_door_phase = door_phase::awaiting_auth;
	m_phase_since_ms = now;
	m_teleport_in_flight = true;
	m_teleport_since_ms = now;
	hb::logger::log<hb::log_channel::sessions>("{}: on the door tile ({},{}) of {}, asking to teleport", m_owner, m_pos.x, m_pos.y,
		m_map_name);
}

void navigator::send_teleport(bot_time now)
{
	hb::net::PacketRequestHeaderOnly request{};
	request.header.msg_id = net::MsgId::RequestTeleport;
	request.header.msg_type = net::MsgType::Confirm;
	m_send(&request, sizeof(request));
	m_door_phase = door_phase::awaiting_arrival;
	m_phase_since_ms = now;
	m_teleport_since_ms = now;
	m_last_action_ms = now;
}

void navigator::on_teleport_approved()
{
	m_teleport_approved_ms = now_ms();   // the server holds it a while whether or not this task claims it
	if (!m_teleport_in_flight || m_door_phase != door_phase::awaiting_auth) return;
	m_door_phase = door_phase::approved;
	m_phase_since_ms = now_ms();
}

void navigator::on_teleport_rejected(int reason)
{
	if (!m_teleport_in_flight || m_door_phase != door_phase::awaiting_auth) return;
	m_teleport_in_flight = false;
	finish(task_status::failed, std::format("teleport refused, reason {}", reason));
}

void navigator::on_init_data(const char* data, std::size_t size)
{
	const auto* init = hb::net::PacketCast<hb::net::PacketResponseInitDataHeader>(data, size);
	if (!init) return;
	const bot_time now = now_ms();
	const std::string previous_map = m_map_name;
	const tile_pos previous_pos = m_pos;
	m_map_name = lowercase_map_name(std::string(init->map_name, std::find(init->map_name, init->map_name + sizeof(init->map_name), '\0')));
	m_pos = {init->pivot_x + hb::shared::view::PlayerPivotOffsetX, init->pivot_y + hb::shared::view::PlayerPivotOffsetY};
	m_grid = m_world.maps.get(m_map_name);
	m_view.reset(static_cast<std::uint16_t>(init->player_object_id), m_pos);
	m_hazards.clear();   // the last map's units; the brain sets this map's
	set_route_dangers({}, m_route_rules);   // the last map's areas; the task on this one sets its own
	const tile_pos origin{init->pivot_x + hb::shared::view::MapDataBufferX, init->pivot_y + hb::shared::view::MapDataBufferY};
	if (!m_view.apply_map_block(origin, data + sizeof(*init), size - sizeof(*init)))
	{
		hb::logger::warn<hb::log_channel::sessions>("{}: the init data's map block does not parse; planning without its entities", m_owner);
	}
	// Every reply to a request sent before the teleport came before this message (one TCP stream): nothing is pending any more
	m_pending = false;
	m_teleport_in_flight = false;
	m_path.clear();
	m_last_action_ms = now;
	m_precast.reset();   // a precast is bound to its map and tile
	m_precast_sent.reset();

	if (m_status != task_status::running) return;
	// A door onto this map (dglv2's, HH-0762) is told from a declined teleport by the move: both answers name this map
	const bool through_door = m_map_name == m_dest_map && (m_dest_map != previous_map || landed_through_map_door(previous_pos));
	if (m_kind == task_kind::door && m_door_phase != door_phase::walking && through_door)
	{
		count(&motion_stats::teleports);
		finish(task_status::done);
		return;
	}
	finish(task_status::failed, std::format("the server placed the bot on {} ({},{}) (was on {})", m_map_name, m_pos.x, m_pos.y,
		previous_map));
}

void navigator::on_motion_reply(const char* data, std::size_t size)
{
	const auto* header = hb::net::PacketCast<hb::net::PacketHeader>(data, size);
	if (!header) return;
	const bot_time now = now_ms();
	switch (header->msg_type)
	{
	case action::Confirm::MoveConfirm:
		on_move_confirm(data, size, now);
		break;
	case action::Confirm::MotionReject:
		on_motion_reject(data, size, now);
		break;
	case action::Confirm::MotionConfirm:
		if (const auto* reply = hb::net::PacketCast<hb::net::PacketResponseMotionConfirm>(data, size);
			reply && m_pending && reply->seq == m_pending_seq)
		{
			note_reply_time(false);
			m_pending = false;
			if (m_pending_kind == motion_kind::precast && m_precast_sent)
			{
				// Accepted: one release may follow, from this tile, once the cast's frames have run from the precast
				m_precast = *m_precast_sent;
				m_precast->confirmed_ms = now;
			}
			m_consecutive_rejects = 0;
			m_consecutive_too_fast = 0;
		}
		break;
	default:
		break;
	}
}

void navigator::on_move_confirm(const char* data, std::size_t size, bot_time now)
{
	const auto* reply = hb::net::PacketCast<hb::net::PacketResponseMotionMoveConfirm>(data, size);
	if (!reply) return;
	if (!m_pending || reply->seq != m_pending_seq)
	{
		count(&motion_stats::stale_replies);
		return;
	}
	note_reply_time(false);
	m_pending = false;
	if (m_pending_kind == motion_kind::step && m_pending_gait == gait::run && reply->stamina_cost == 0)
	{
		// Free with SP left is firm stamina: a real run. Free at 0 SP the server walked it and charged a walk: pace it as one. The SP
		// notify came first (one stream), so body() already shows the empty pool.
		if (const gait_body now_body = body(); now_body.sp <= 0)
		{
			m_next_step_ms = std::max(m_next_step_ms, m_pending_sent_ms + step_interval(gait::walk, now_body.frozen));
			count(&motion_stats::runs_walked);
		}
	}
	m_pos = {reply->x + hb::shared::view::CenterX, reply->y + hb::shared::view::CenterY};
	if (m_pending_dir != 0) m_dir = m_pending_dir;
	m_view.apply_map_block({reply->x, reply->y}, data + sizeof(*reply), size - sizeof(*reply));
	m_view.prune(m_pos, now);
	m_last_action_ms = now;
	m_consecutive_rejects = 0;
	m_consecutive_too_fast = 0;
	count(&motion_stats::steps_confirmed);

	if (m_pos == m_pending_target && m_path_next < m_path.size() && m_path[m_path_next] == m_pos)
	{
		++m_path_next;
	}
	else
	{
		m_path.clear();   // not where the path expected: plan again from here
	}
}

void navigator::on_motion_reject(const char* data, std::size_t size, bot_time now)
{
	const auto* reply = hb::net::PacketCast<hb::net::PacketResponseMotionReject>(data, size);
	if (!reply) return;
	if (!m_pending || reply->seq != m_pending_seq)
	{
		count(&motion_stats::stale_replies);
		return;
	}
	note_reply_time(true);
	m_pending = false;
	const tile_pos refused_target = m_pending_target;
	const tile_pos sent_from = m_pos;
	m_pos = {reply->x, reply->y};   // where the server has the bot, whatever the reason
	m_view.set_self(m_pos);
	m_path.clear();

	const int reason = reply->reason;
	const int wait_ms = reply->wait_ms;
	if (reason >= 0 && reason < static_cast<int>(m_task_stats.rejected.size()))
	{
		++m_task_stats.rejected[reason];
		++m_total_stats.rejected[reason];
	}
	const bool was_step = m_pending_kind == motion_kind::step;
	const std::string_view reason_name = action::to_string(static_cast<action::motion_reject::type>(reason));
	hb::logger::log<hb::log_channel::sessions>("{}: {} ({},{}) -> ({},{}) refused: {}, server tile ({},{}), wait {} ms", m_owner,
		motion_kind_name(m_pending_kind), sent_from.x, sent_from.y, refused_target.x, refused_target.y, reason_name, m_pos.x, m_pos.y, wait_ms);
	if (reason == action::motion_reject::blocked_terrain)
	{
		// The step was planned on the tile map: a tile it calls open that the server calls terrain is a map data mismatch
		if (was_step && m_grid && m_grid->walkable(refused_target.x, refused_target.y))
		{
			note_terrain_refused(m_owner, m_map_name, sent_from.x, sent_from.y, refused_target.x, refused_target.y);
		}
	}
	else if (refusal_watched(reason_name))   // too_fast and blocked_entity come often and are ignored by default: no formatting for them
	{
		note_refusal(m_owner, report_kind::game_bug, reason_name, std::format("{} ({},{}) -> ({},{}) on {}", motion_kind_name(m_pending_kind),
			sent_from.x, sent_from.y, refused_target.x, refused_target.y, m_map_name), std::format("ResponseMotionReject {}, wait {} ms",
			reason_name, wait_ms));
	}

	switch (reason)
	{
	case action::motion_reject::blocked_entity:
		if (was_step) m_view.block_until(refused_target, now + entity_block_ms);
		break;
	case action::motion_reject::blocked_terrain:
		if (was_step) m_view.block_for_map(refused_target);
		break;
	case action::motion_reject::bad_origin:
		break;
	case action::motion_reject::too_fast:
		m_next_step_ms = now + std::max<bot_time>(static_cast<bot_time>(wait_ms), too_fast_min_wait_ms);
		break;
	default:
		m_next_step_ms = now + other_reject_wait_ms;
		break;
	}

	if (reason == action::motion_reject::too_fast && ++m_consecutive_too_fast > max_consecutive_too_fast)
	{
		// The server disconnects past ten timing refusals in a clump (action_state.h): stop well before that
		finish(task_status::failed, std::format("{} too_fast refusals in a row", m_consecutive_too_fast));
	}
	else if (++m_consecutive_rejects > max_consecutive_rejects)
	{
		finish(task_status::failed, std::format("{} refusals in a row", m_consecutive_rejects));
	}
}

} // namespace hb::bot_host
