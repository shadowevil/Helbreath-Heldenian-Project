// bot_brain.cpp: the brain skeleton: knowledge, build, decisions and the brain file. Notes: bot_brain.h.

#include "bot_brain.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_session.h"
#include "bot_tasks.h"
#include "log.h"
#include <format>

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
		log_decision(context, "logout 1.00 | wander 0.00, leaving");
		return std::make_unique<logout_task>(context);
	}
	log_decision(context, "wander 1.00 | logout 0.00");
	return std::make_unique<wander_task>(context);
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
