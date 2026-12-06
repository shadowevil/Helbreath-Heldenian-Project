// bot_population.cpp: the wave, the logins and leaves, and the per-minute CSV. Notes: bot_population.h.

#include "bot_population.h"
#include "bot_clock.h"
#include "bot_log_channels.h"
#include "log.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <numbers>

namespace hb::bot_host
{

constexpr bot_time minute_ms = 60000;
constexpr bot_time failure_cooldown_ms = 30000;   // after a failed session, times the failures in a row (at most 10)
constexpr int max_cooldown_steps = 10;
constexpr bot_time task_retry_ms = 5000;               // after a failed task, times the failures in a row,
constexpr bot_time task_retry_max_ms = 60000;          // ... at most this
constexpr int max_task_failures = 5;                   // failed tasks in a row before the bot is sent home (one report line)
constexpr bot_time drain_stagger_min_ms = 2000;        // at shutdown, each bot starts leaving this long after the drain,
constexpr bot_time drain_stagger_max_ms = 60000;       // ... at random up to this
constexpr std::size_t leaver_pool = 3;                 // a leaver is drawn from this many of the longest online
constexpr int leave_spacing_min_ms = 1000;             // between two bots chosen to leave
constexpr int leave_spacing_max_ms = 6000;

/// <summary>The bot's home town: no citizenship yet (a traveller), so derived from its number: odd aresden, even elvine.</summary>
static std::string home_town_of(int number)
{
	return number % 2 == 1 ? "aresden" : "elvine";
}

population_wave::population_wave(const population_settings& settings, std::mt19937 random)
	: m_settings(settings)
	, m_random(std::move(random))
{
}

int population_wave::target(bot_time elapsed_ms)
{
	const int low = std::max(m_settings.min, 0);
	const int high = std::max(m_settings.max, low);
	const double midpoint = (low + high) / 2.0;
	const double amplitude = (high - low) / 2.0;
	const double period = m_settings.period_minutes > 0.0 ? m_settings.period_minutes : 1440.0;
	const double minutes = elapsed_ms / static_cast<double>(minute_ms) + m_settings.phase_minutes;

	const std::int64_t minute = elapsed_ms / minute_ms;
	if (minute != m_jitter_minute)
	{
		const double jitter = std::clamp(m_settings.jitter, 0.0, 1.0);
		m_jitter = std::uniform_real_distribution<double>(-jitter, jitter)(m_random);
		m_jitter_minute = minute;
	}
	const double value = midpoint + amplitude * std::sin(2.0 * std::numbers::pi * minutes / period) + m_jitter * amplitude;
	return std::clamp(static_cast<int>(std::lround(value)), low, high);
}

/// <summary>A seed from random_device mixed with the steady clock and a salt, so runs differ even where random_device is deterministic.</summary>
static std::mt19937 seeded_engine(std::random_device& device, int salt)
{
	const auto ticks = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
	std::seed_seq seq{device(), device(), static_cast<std::uint32_t>(ticks), static_cast<std::uint32_t>(ticks >> 32),
		static_cast<std::uint32_t>(salt)};
	return std::mt19937(seq);
}

bot_population::bot_population(const session_context& context, const std::filesystem::path& log_dir)
	: m_context(context)
{
	std::random_device device;
	m_wave.emplace(context.config.population, seeded_engine(device, -1));
	m_random = seeded_engine(device, -2);
	const account_settings& accounts = context.config.accounts;
	const int bots = std::clamp(context.config.population.max, 1, accounts.pool_size);   // accounts_valid holds start + pool_size to six digits
	for (int i = 0; i < bots; ++i)
	{
		auto agent = std::make_unique<bot_agent>();
		agent->number = accounts.start + i;
		agent->home_town = home_town_of(agent->number);
		agent->random = seeded_engine(device, agent->number);
		m_agents.push_back(std::move(agent));
	}

	const auto unix_seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	const std::filesystem::path csv_file = log_dir / std::format("population_{}.csv", unix_seconds);
	m_csv.open(csv_file, std::ios::binary | std::ios::trunc);
	if (!m_csv) hb::logger::warn("Population: cannot write {}; the run goes on without its CSV", csv_file.string());
	m_csv << "minute,elapsed_s,target,online,logging_in,in_game,leaving,logins,logouts_inside,logouts_outside,failures,deaths\n";
	m_started_ms = now_ms();
	m_next_csv_ms = m_started_ms;
	m_next_login_ms = m_started_ms;
	m_next_leave_ms = m_started_ms;

	const population_settings& wave = context.config.population;
	hb::logger::log("Population: {} bots (accounts {}..{}), target {}..{} over {} min, jitter {}, {} logins a minute; CSV {}", bots,
		accounts.start, accounts.start + bots - 1, wave.min, wave.max, wave.period_minutes, wave.jitter, wave.logins_per_minute,
		csv_file.string());
}

void bot_population::update()
{
	const bot_time now = now_ms();
	for (auto& agent : m_agents) update_agent(*agent, now);

	if (m_forced)
	{
		// Every tick: a bot that died and stood up after the force, or was still logging in, leaves too
		for (auto& agent : m_agents)
		{
			if (agent->session) agent->session->request_logout();
		}
	}

	const counts current = count();
	const int target = m_draining ? 0 : m_wave->target(now - m_started_ms);
	m_last_target = target;
	schedule(now, target, current);
	if (reached(now, m_next_csv_ms))
	{
		write_csv_row(now, target, current);
		m_next_csv_ms += minute_ms;
	}
}

void bot_population::update_agent(bot_agent& agent, bot_time now)
{
	if (!agent.session) return;
	bot_session& session = *agent.session;
	session.update();
	if (session.finished())
	{
		on_session_end(agent, now);
		return;
	}
	if (session.current_state() != bot_session::state::in_game) return;
	if (!agent.online_since_ms)
	{
		agent.online_since_ms = now;
		++m_entered;
	}
	if (agent.leave_at_ms && reached(now, *agent.leave_at_ms))
	{
		agent.leave_at_ms.reset();
		agent.leaving = true;
		hb::logger::log<hb::log_channel::sessions>("{}: leaving (drain); finishing its {} task first", session.account(),
			agent.task ? agent.task->name() : "next");
	}

	task_context context{session, m_context.world, m_context.config, agent.home_town, agent.random};
	if (!agent.task)
	{
		if (agent.next_task_at_ms && !reached(now, *agent.next_task_at_ms)) return;   // backing off after a failed task
		agent.next_task_at_ms.reset();
		if (agent.leaving)
		{
			agent.task = std::make_unique<logout_task>(context);
			agent.logout_assigned = true;
		}
		else
		{
			agent.task = choose_task(context);
		}
	}
	else if (agent.leaving && !agent.logout_assigned)
	{
		agent.task->request_stop();
	}

	const task_result result = agent.task->update(context, now);
	if (result == task_result::running) return;
	if (result == task_result::failed)
	{
		on_task_failed(agent, now);
	}
	else
	{
		agent.task_failures = 0;
	}
	if (agent.logout_assigned) session.request_logout();   // the logout task never ends by itself; if it did, leave where it stands
	agent.task.reset();
}

void bot_population::on_task_failed(bot_agent& agent, bot_time now)
{
	const bot_session& session = *agent.session;
	++m_task_failures[std::format("{}: {}", agent.task->name(), agent.task->failure())];
	++agent.task_failures;
	agent.next_task_at_ms = now + std::min<bot_time>(task_retry_ms * agent.task_failures, task_retry_max_ms);
	hb::logger::warn<hb::log_channel::sessions>("{}: {} task failed ({} in a row): {}", session.account(), agent.task->name(),
		agent.task_failures, agent.task->failure());
	if (agent.task_failures == max_task_failures && !agent.leaving)
	{
		// One line, then the bot leaves the proper way instead of failing on and on
		hb::logger::warn<hb::log_channel::sessions>("{}: report candidate: {} tasks failed in a row on {}; the bot leaves", session.account(),
			agent.task_failures, session.navigation().map_name());
		agent.leaving = true;
	}
}

void bot_population::on_session_end(bot_agent& agent, bot_time now)
{
	const bot_session& session = *agent.session;
	m_deaths += session.deaths();
	const int cooldown_s = std::clamp(m_context.config.population.relogin_cooldown_seconds, 0, 86400);
	if (session.current_state() == bot_session::state::done)
	{
		agent.consecutive_failures = 0;
		agent.available_at_ms = now + static_cast<bot_time>(cooldown_s) * 1000;
		if (!agent.online_since_ms)
		{
			++m_abandoned;
		}
		else
		{
			const auto listed = town_buildings(m_context.config, agent.home_town);
			const bool inside = std::find(listed.begin(), listed.end(), session.logout_map()) != listed.end();
			++(inside ? m_logouts_inside : m_logouts_outside)[session.logout_map()];
			const auto line = std::format("{}: left on {} ({}), home {}, after {:.1f} s untouched, online {} s, deaths {}", session.account(),
				session.logout_map(), inside ? "a listed building" : "NOT a listed building", agent.home_town, session.logout_stood_ms() / 1000.0,
				(now - *agent.online_since_ms) / 1000, session.deaths());
			if (inside)
			{
				hb::logger::log<hb::log_channel::sessions>("{}", line);
			}
			else
			{
				hb::logger::warn<hb::log_channel::sessions>("{}", line);
			}
		}
	}
	else
	{
		++m_failures[session.failure_reason()];
		agent.consecutive_failures = std::min(agent.consecutive_failures + 1, max_cooldown_steps);
		agent.available_at_ms = now + std::max(failure_cooldown_ms * static_cast<bot_time>(agent.consecutive_failures),
			static_cast<bot_time>(cooldown_s) * 1000);
	}
	agent.session.reset();
	agent.task.reset();
	agent.leaving = false;
	agent.logout_assigned = false;
	agent.online_since_ms.reset();
	agent.leave_at_ms.reset();
	agent.next_task_at_ms.reset();
	agent.task_failures = 0;
}

bot_population::counts bot_population::count() const
{
	counts result;
	for (const auto& agent : m_agents)
	{
		if (!agent->session || agent->session->finished()) continue;
		const auto state = agent->session->current_state();
		if (state == bot_session::state::in_game || state == bot_session::state::logging_out)
		{
			++result.in_game;
			if (agent->leaving || state == bot_session::state::logging_out) ++result.leaving;
		}
		else
		{
			++result.logging_in;
		}
	}
	return result;
}

void bot_population::schedule(bot_time now, int target, const counts& current)
{
	if (!m_draining && current.active() < target && may_log_in(now))
	{
		bot_agent* next = nullptr;
		for (auto& agent : m_agents)
		{
			if (agent->session || !reached(now, agent->available_at_ms)) continue;
			if (!next || agent->available_at_ms < next->available_at_ms) next = agent.get();
		}
		if (next) log_in(*next, now);
	}
	// While draining every bot already has its own leave time
	if (!m_draining && current.active() > target && reached(now, m_next_leave_ms)) choose_leaver(now);
}

bool bot_population::may_log_in(bot_time now)
{
	const int per_minute = std::max(m_context.config.population.logins_per_minute, 1);
	while (!m_login_times.empty() && reached(now, m_login_times.front() + minute_ms)) m_login_times.pop_front();
	return static_cast<int>(m_login_times.size()) < per_minute && reached(now, m_next_login_ms);
}

void bot_population::log_in(bot_agent& agent, bot_time now)
{
	agent.session = std::make_unique<bot_session>(m_context, agent.number);
	agent.session->start();
	m_login_times.push_back(now);
	const int spacing = static_cast<int>(minute_ms) / std::max(m_context.config.population.logins_per_minute, 1);
	m_next_login_ms = now + static_cast<bot_time>(std::uniform_int_distribution<int>(spacing / 2, spacing * 3 / 2)(m_random));
	++m_logins;
}

void bot_population::choose_leaver(bot_time now)
{
	std::vector<bot_agent*> candidates;
	for (auto& agent : m_agents)
	{
		if (agent->session && !agent->leaving && agent->session->current_state() == bot_session::state::in_game) candidates.push_back(agent.get());
	}
	if (candidates.empty()) return;
	const std::size_t pool = std::min<std::size_t>(candidates.size(), leaver_pool);
	std::partial_sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(pool), candidates.end(),
		[](const bot_agent* a, const bot_agent* b) { return a->online_since_ms < b->online_since_ms; });   // all in game, so all set
	bot_agent* chosen = candidates[std::uniform_int_distribution<std::size_t>(0, pool - 1)(m_random)];
	m_next_leave_ms = now + static_cast<bot_time>(std::uniform_int_distribution<int>(leave_spacing_min_ms, leave_spacing_max_ms)(m_random));
	chosen->leaving = true;
	hb::logger::log<hb::log_channel::sessions>("{}: chosen to leave (target {}); finishing its {} task first", chosen->session->account(),
		m_last_target, chosen->task ? chosen->task->name() : "next");
}

void bot_population::drain(const std::string& why)
{
	if (m_draining) return;
	m_draining = true;
	m_drain_started_ms = now_ms();
	// Each bot gets its own moment to start leaving, a few seconds to a minute away, so they do not all go on one tick (d-159)
	int staggered = 0;
	for (auto& agent : m_agents)
	{
		if (!agent->session || agent->leaving) continue;
		agent->leave_at_ms = m_drain_started_ms + std::uniform_int_distribution<bot_time>(drain_stagger_min_ms, drain_stagger_max_ms)(m_random);
		++staggered;
	}
	hb::logger::log("Population draining ({}): {} bots leave through a building over the next minute", why, staggered);
}

void bot_population::force_logout()
{
	if (m_forced) return;
	m_forced = true;
	m_draining = true;
	hb::logger::warn("Population: logging every bot out where it stands");
}

bool bot_population::empty() const
{
	return std::none_of(m_agents.begin(), m_agents.end(), [](const auto& agent) { return agent->session != nullptr; });
}

void bot_population::write_csv_row(bot_time now, int target, const counts& current)
{
	int inside = 0;
	int outside = 0;
	int failures = 0;
	int deaths = m_deaths;
	for (const auto& [map, logouts] : m_logouts_inside) inside += logouts;
	for (const auto& [map, logouts] : m_logouts_outside) outside += logouts;
	for (const auto& [reason, times] : m_failures) failures += times;
	for (const auto& agent : m_agents)
	{
		if (agent->session) deaths += agent->session->deaths();
	}
	m_csv << std::format("{},{},{},{},{},{},{},{},{},{},{},{}\n", m_csv_minute++, (now - m_started_ms) / 1000, target, current.online(),
		current.logging_in, current.in_game, current.leaving, m_logins, inside, outside, failures, deaths);
	m_csv.flush();
	hb::logger::log("Population: target {}, online {} (logging in {}, in game {}, leaving {})", target, current.online(), current.logging_in,
		current.in_game, current.leaving);
}

void bot_population::log_summary() const
{
	hb::logger::log("Population summary: {} logins, {} reached the game, {} abandoned before it, deaths {}", m_logins, m_entered, m_abandoned,
		m_deaths);
	for (const auto& [map, logouts] : m_logouts_inside) hb::logger::log("  logged out inside {}: {}", map, logouts);
	for (const auto& [map, logouts] : m_logouts_outside) hb::logger::warn("  logged out outside a listed building, on {}: {}", map, logouts);
	for (const auto& [reason, times] : m_failures) hb::logger::warn("  session failed {} x: {}", times, reason);
	for (const auto& [reason, times] : m_task_failures) hb::logger::warn("  task failed {} x: {}", times, reason);
}

} // namespace hb::bot_host
