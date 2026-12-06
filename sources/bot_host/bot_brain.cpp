// bot_brain.cpp: the brain skeleton: knowledge, build, decisions and the brain file. Notes: bot_brain.h.

#include "bot_brain.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_planner.h"
#include "bot_session.h"
#include "bot_tasks.h"
#include "bot_tasks_hunt.h"
#include "log.h"
#include <algorithm>
#include <format>
#include <optional>
#include <vector>

namespace hb::bot_host
{

bot_brain::bot_brain(std::string account, int account_number, const bot_config& config, const game_data& data,
	std::filesystem::path knowledge_dir)
	: m_config(config)
	, m_data(data)
	, m_knowledge_dir(std::move(knowledge_dir))
	, m_knowledge(std::move(account), account_number, config.brain)
{
}

void bot_brain::on_login()
{
	m_knowledge.load(m_knowledge_dir);
	m_knowledge.begin_session();
	m_character_known = false;
	m_play_mark_ms.reset();
	m_start_exp.reset();
	m_counters = {};
	m_last_was_wander = false;
}

void bot_brain::update(const bot_session& session, bot_time now)
{
	const bot_character& character = session.character();
	if (!m_character_known && character.have_contents && character.have_items)
	{
		on_character_known(session, now);
	}
	if (m_character_known && reached(now, m_next_save_ms))
	{
		note(session, now);
		m_knowledge.save(m_knowledge_dir);
		m_next_save_ms = now + save_interval_ms;
	}
}

void bot_brain::on_character_known(const bot_session& session, bot_time now)
{
	m_character_known = true;
	m_play_mark_ms = now;
	m_next_save_ms = now + save_interval_ms;
	const bot_character& character = session.character();
	m_start_exp = m_data.total_exp(character.level, character.exp);

	if (!m_knowledge.build_known())
	{
		// The stats were spent already: a character this session created spent them by the personality's build, an older one
		// (created before builds) shows its own
		const build_kind shown = infer_build(character.stats);
		m_knowledge.set_build(shown);
		hb::logger::log<hb::log_channel::brain>("{}: build {} ({}; personality {})", m_knowledge.account(), build_name(shown),
			session.created_character() ? "created by it" : "inferred from the character's stats", build_name(m_knowledge.traits().build));
	}
	hb::logger::log<hb::log_channel::brain>("{}: '{}' known: {}", m_knowledge.account(), session.character_name(), character.summary());
	note(session, now);
	m_knowledge.save(m_knowledge_dir);
}

void bot_brain::on_logout(const bot_session& session, bot_time now)
{
	if (!m_character_known) return;   // never reached the game: nothing new to keep
	hb::logger::log<hb::log_channel::brain>("{}: '{}' at logout: {}", m_knowledge.account(), session.character_name(), session.character().summary());
	note(session, now);
	m_knowledge.save(m_knowledge_dir);
	m_character_known = false;
}

void bot_brain::note(const bot_session& session, bot_time now)
{
	if (m_play_mark_ms)
	{
		m_knowledge.add_play_seconds(static_cast<double>(now - *m_play_mark_ms) / 1000.0);
		m_play_mark_ms = now;
	}
	const bot_character& character = session.character();
	const std::string map = session.navigation().map_name();
	m_knowledge.note_character(session.character_name(), character.level, character.exp, map);
}

std::unique_ptr<bot_task> bot_brain::next_task(task_context& context, bool leaving)
{
	if (leaving)
	{
		log_decision(context, "logout 1.00 | hunt 0.00 | wander 0.00, leaving");
		return std::make_unique<logout_task>(context);
	}
	// A player now and then walks about town between hunts, a sociable one more often; never two walks running
	const double wander_score = m_last_was_wander ? 0.0 : 0.05 + 0.15 * m_knowledge.traits().sociability;
	if (m_character_known && !chance(context.random, wander_score))
	{
		if (auto hunt = make_hunt(context, wander_score))
		{
			m_last_was_wander = false;
			return hunt;
		}
	}
	m_last_was_wander = true;
	log_decision(context, std::format("wander {:.2f} | hunt {}", wander_score, m_character_known ? "not chosen" : "waits for the character"));
	return std::make_unique<wander_task>(context);
}

std::unique_ptr<bot_task> bot_brain::make_hunt(task_context& context, double wander_score)
{
	const bot_character& character = context.session.character();
	const navigator& nav = context.session.navigation();
	const int level = std::max(character.level, 1);
	const std::vector<hunting_spot> spots = hunting_spots(m_data, starter_maps(), level, character.max_hp);
	const std::vector<std::optional<int>> doors = spot_doors(m_data.world(), nav.map_name(), spots, level);
	const auto choice = choose_spot(spots, doors, nav.map_name(), home_farm_of(context.home_town), m_knowledge.traits().curiosity, context.random);
	if (!choice)
	{
		// Once per no_spot_warning_ms at warn (it holds until the bot levels or moves); the repeats on debug
		const bot_time now = now_ms();
		const auto line = std::format("{}: report candidate: no reachable hunting spot from {} at level {} ({} spots known)",
			m_knowledge.account(), nav.map_name(), level, spots.size());
		if (reached(now, m_next_no_spot_warning_ms))
		{
			m_next_no_spot_warning_ms = now + no_spot_warning_ms;
			hb::logger::warn<hb::log_channel::brain>("{}", line);
		}
		else
		{
			hb::logger::debug<hb::log_channel::brain>("{}", line);
		}
		return nullptr;
	}
	const hunting_spot& spot = spots[*choice];
	// A hunt lasts 10 to 40 minutes, longer for a bot that likes long sessions
	const double length_scale = std::clamp(m_knowledge.traits().session_minutes / 90.0, 0.5, 2.0);
	const int minutes = static_cast<int>(random_between(context.random, 10, 40) * length_scale);
	const npc_info* npc = m_data.npc(spot.npc_config_id);
	log_decision(context, std::format("hunt({} {},{} {} x{}) {:.2f} | wander {:.2f} ({} spots, {} doors away, {} min)", spot.map, spot.x, spot.y,
		npc ? npc->name : "?", spot.max_mobs, spot.value, wander_score, spots.size(), doors[*choice].value_or(0), minutes));
	return std::make_unique<hunt_task>(context, spot, static_cast<bot_time>(std::max(minutes, 5)) * 60000);
}

void bot_brain::note_kill(int config_id, int swings, int damage_taken, int hits_taken)
{
	++m_counters.kills;
	m_knowledge.learn_kill(config_id, swings, hits_taken > 0 ? static_cast<double>(damage_taken) / hits_taken : 0.0, hits_taken > 0);
}

void bot_brain::note_items(int picked_up, int left)
{
	m_counters.items += picked_up;
	m_counters.items_left += left;
}

std::unique_ptr<bot_task> bot_brain::recovery_task(task_context& context, bot_time duration_ms)
{
	log_decision(context, std::format("wander 1.00, {} s after a fault", duration_ms / 1000));
	return std::make_unique<wander_task>(context, duration_ms);
}

void bot_brain::log_decision(const task_context& context, std::string_view scores) const
{
	if (!m_config.brain.decision_log) return;
	const bot_character& character = context.session.character();
	hb::logger::log<hb::log_channel::brain>("{} plan: {} (level {}, {}, {}, gold {})", m_knowledge.account(), scores, character.level,
		build_name(m_knowledge.build()), context.session.navigation().map_name(), character.gold());
}

} // namespace hb::bot_host
