// bot_population.cpp: the wave, the logins and leaves, and the per-minute CSV. Notes: bot_population.h.

#include "bot_population.h"
#include "bot_clock.h"
#include "bot_errands.h"
#include "bot_exploit_pairing.h"
#include "bot_exploit_probes_balance.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_perf.h"
#include "bot_planner.h"
#include "bot_reports.h"
#include "bot_tasks_hunt.h"
#include "bot_thoughts.h"
#include "game/action/action_result.h"
#include "log.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <format>
#include <numbers>
#include <stdexcept>

namespace hb::bot_host
{

constexpr bot_time minute_ms = 60000;
constexpr bot_time drain_stagger_min_ms = 2000;        // at shutdown, each bot starts leaving this long after the drain,
constexpr bot_time drain_stagger_max_ms = 60000;       // ... at random up to this
constexpr std::size_t leaver_pool = 3;                 // a leaver is drawn from this many of the longest online
constexpr int leave_spacing_min_ms = 1000;             // between two bots chosen to leave
constexpr int leave_spacing_max_ms = 6000;
constexpr bot_time fault_wander_ms = 60000;            // after a caught exception the bot wanders this long (HH-0663)
constexpr bot_time fault_window_ms = 60 * minute_ms;   // faults counted over this long,
constexpr std::size_t faults_before_logout = 3;        // ... and this many log the bot out where it stands
constexpr bot_time progress_interval_ms = 10 * minute_ms;

/// <summary>The bot's home town: no citizenship yet (a traveller), so derived from its number: odd aresden, even elvine.</summary>
static std::string home_town_of(int number)
{
	return number % 2 == 1 ? "aresden" : "elvine";
}

/// <summary>Tells the agent's session whether it is an exploit finder and points its message tap at the finder's runner, or clears both
/// (HH-0757).</summary>
static void attach_probes(bot_agent& agent)
{
	if (!agent.session) return;
	agent.session->set_probe_role(agent.probes != nullptr);
	if (!agent.probes)
	{
		agent.session->set_probe_tap({});
		return;
	}
	agent.session->set_probe_tap([runner = agent.probes.get()](std::span<const char> message) { runner->observe(message); });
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

/// <summary>The hunting spot a bot stands at for its social life (HH-0670): the hunt's spot key once it is on the spot's map past its
/// travel; empty otherwise (a party is for the bots and players sharing a spot).</summary>
static std::string social_spot(const bot_agent& agent)
{
	if (!agent.task || agent.task->name() != "hunt" || !agent.session) return {};
	const std::string_view phase = agent.task->phase_name();
	if (phase == "travel" || phase == "starting") return {};
	const std::string& key = agent.brain->current_spot().key;
	const std::string& map = agent.session->navigation().map_name();
	return key.size() > map.size() && key.starts_with(map) && key[map.size()] == ' ' ? key : std::string();
}

/// <summary>A seed from random_device mixed with the steady clock and a salt, so runs differ even where random_device is deterministic.</summary>
static std::mt19937 seeded_engine(std::random_device& device, int salt)
{
	const auto ticks = static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
	std::seed_seq seq{device(), device(), static_cast<std::uint32_t>(ticks), static_cast<std::uint32_t>(ticks >> 32),
		static_cast<std::uint32_t>(salt)};
	return std::mt19937(seq);
}

bot_population::bot_population(const session_context& context, const std::filesystem::path& log_dir, const std::filesystem::path& shared_dir)
	: m_context(context)
{
	perf().configure(context.config.perf);
	if (context.config.shared.enabled)
	{
		try
		{
			m_shared = std::make_unique<shared_store>(context.config.shared, shared_dir, unix_seconds());
		}
		catch (const std::exception& failure)
		{
			hb::logger::warn("Shared pools: cannot be set up ({}); the run goes on without shared learning", failure.what());
		}
	}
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
		agent->brain = std::make_unique<bot_brain>(bot_account_name(accounts, agent->number), agent->number, context.config, context.data,
			context.knowledge_dir);
		agent->brain->attach_shared(m_shared.get(), agent->home_town);
		m_agents.push_back(std::move(agent));
	}
	const exploit_settings& exploit = context.config.exploit;
	if (exploit.enabled)
	{
		m_probe_board.emplace(exploit);
		m_finders = pick_finders(exploit, accounts.start, bots, context.config.brain.seed);
		const auto assign = [this](const std::vector<int>& numbers, finder_role role)
		{
			for (const int number : numbers) assign_finder(agent_of(number), role);
		};
		assign(m_finders.aresden, finder_role::aresden);
		assign(m_finders.elvine, finder_role::elvine);
		assign(m_finders.traveller, finder_role::traveller);
		pairing().configure(exploit, make_pair_planners(exploit, m_context.world), &m_context.world.world, &m_context.config.travel);   // HH-0779
		hb::logger::log<hb::log_channel::sessions>("Exploit finders (HH-0757): {}; {}; probes start only where the server allows them", finder_split(),
			exploit.keep_online ? "held online outside the wave" : "online with the wave");
	}

	const std::int64_t started_unix = unix_seconds();
	const std::filesystem::path csv_file = log_dir / std::format("population_{}.csv", started_unix);
	m_csv.open(csv_file, std::ios::binary | std::ios::trunc);
	if (!m_csv) hb::logger::warn("Population: cannot write {}; the run goes on without its CSV", csv_file.string());
	m_csv << "minute,elapsed_s,target,online,logging_in,in_game,leaving,logins,logouts_inside,logouts_outside,failures,deaths\n";
	const std::filesystem::path progress_file = log_dir / std::format("progress_{}.csv", started_unix);
	m_progress.open(progress_file, std::ios::binary | std::ios::trunc);
	if (!m_progress) hb::logger::warn("Population: cannot write {}; the run goes on without it", progress_file.string());
	m_progress << "elapsed_s,account,character,build,level,exp,exp_to_next,exp_per_hour,gold,map,deaths,online_s,task,kills,kills_per_hour,"
		"items,items_left,courtesy_skips,swings,pickups,too_fast,combat_mode,bag_used,citizen,points_unspent,stats,"
		"hp,max_hp,hunger,poisoned,potions,food,cures,escapes,recalls,rests,deaths_remembered,"
		"errands,errands_failed,sold_gold,spent_gold,banked_gold,bank_gold,weapon,weapon_durability,"
		"spot,spot_exp_per_hour,spot_measured_exp_per_hour,spot_hours,spot_visits,idles,idle_s\n";
	m_started_ms = now_ms();
	m_next_progress_ms = m_started_ms + progress_interval_ms;
	m_next_csv_ms = m_started_ms;
	m_next_login_ms = m_started_ms;
	m_next_leave_ms = m_started_ms;

	const population_settings& wave = context.config.population;
	const std::string login_pace = wave.login_batch_size > 0
		? std::format("{} logins every {} min, {} s apart", wave.login_batch_size, wave.login_batch_minutes, wave.login_batch_spacing_seconds)
		: std::format("{} logins a minute", wave.logins_per_minute);
	hb::logger::log("Population: {} bots (accounts {}..{}), target {}..{} over {} min, jitter {}, {}; CSV {}", bots,
		accounts.start, accounts.start + bots - 1, wave.min, wave.max, wave.period_minutes, wave.jitter, login_pace, csv_file.string());
	reports().set_locator([this](std::string_view account) { return locate(account); });
}

bot_population::~bot_population()
{
	reports().set_locator({});
	pairing().reset();   // its bodies hold the agents' sessions
}

std::optional<report_where> bot_population::locate(std::string_view account) const
{
	for (const auto& agent : m_agents)
	{
		if (agent->brain->knowledge().account() != account) continue;
		report_where where;
		where.build = std::string(build_name(agent->brain->build()));
		if (agent->task) where.task = std::format("{} ({})", agent->task->name(), agent->task->phase_name());
		if (agent->session)
		{
			const bot_session& session = *agent->session;
			where.character = session.character_name();
			where.map = session.navigation().map_name();
			where.x = session.navigation().position().x;
			where.y = session.navigation().position().y;
			where.level = session.character().level;
		}
		return where;
	}
	return std::nullopt;
}

void bot_population::update()
{
	const auto update_start = std::chrono::steady_clock::now();
	const bot_time now = now_ms();
	if (m_shared) m_shared->update(static_cast<double>(now - m_started_ms) / 1000.0, unix_seconds());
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
	// Finders held online are outside the wave: the regular bots fill what is left of its target once the finders that are online (or
	// logging in) are taken off; one backing off or retrying its login leaves its slot to a regular bot meanwhile (HH-0757, d-199)
	if (m_probe_board)
	{
		const counts regular = count(true);
		schedule(now, regular_target(target, current.online() - regular.online()), regular);
	}
	else
	{
		schedule(now, target, current);
	}
	if (reached(now, m_next_csv_ms))
	{
		write_csv_row(now, target, current);
		m_next_csv_ms += minute_ms;
	}
	if (reached(now, m_next_progress_ms))
	{
		write_progress_rows(now);
		m_next_progress_ms += progress_interval_ms;
	}

	const auto update_end = std::chrono::steady_clock::now();
	perf().note_population(update_end - update_start, m_last_update_start ? update_start - *m_last_update_start : std::chrono::steady_clock::duration::zero());
	m_last_update_start = update_start;
	perf().report_if_due(update_end, current.online());
}

void bot_population::note_decision(bot_agent& agent)
{
	const auto now = std::chrono::steady_clock::now();
	perf().note_decision();
	if (agent.last_decision_at) perf().note_decision_gap(now - *agent.last_decision_at);
	agent.last_decision_at = now;
}

void bot_population::update_agent(bot_agent& agent, bot_time now)
{
	if (!agent.session) return;
	try
	{
		run_agent(agent, now);
	}
	catch (const std::exception& failure)
	{
		on_agent_fault(agent, now, failure.what());
	}
	catch (...)
	{
		on_agent_fault(agent, now, "an exception that is not a std::exception");
	}
}

void bot_population::on_agent_fault(bot_agent& agent, bot_time now, const std::string& what)
{
	try
	{
		handle_agent_fault(agent, now, what);
	}
	catch (...)
	{
		try
		{
			hb::logger::error<hb::log_channel::sessions>("bot {}: report candidate: handling its fault threw as well; the session is dropped "
				"and the bot benched for an hour", agent.number);
			file_report(agent.brain->knowledge().account(), "fault_handling", "handling its fault threw as well; the session is dropped and "
				"the bot benched for an hour", "is this a bug in the fault handling");
		}
		catch (...)
		{
			// Even the log line failed; dropping the session below is all that is left to do
		}
		drop_task(agent, now);   // books an open visit; cannot throw
		clear_session(agent);
		agent.benched = true;
		agent.available_at_ms = now + fault_window_ms;
	}
}

void bot_population::handle_agent_fault(bot_agent& agent, bot_time now, const std::string& what)
{
	while (!agent.faults.empty() && reached(now, agent.faults.front() + fault_window_ms)) agent.faults.pop_front();
	agent.faults.push_back(now);
	const std::string account = agent.brain->knowledge().account();
	const std::string task = agent.task ? std::format("{} ({})", agent.task->name(), agent.task->phase_name()) : "none";
	report_candidate(account, "exception", std::format("exception in its update (task {}): {}; the task is dropped (fault {} in the last hour)", task,
		what, agent.faults.size()), "is this a bug in that task", hb::log_channel::sessions, hb::logger::level::error);
	drop_task(agent, now);
	agent.next_task_at_ms.reset();
	if (!agent.session)
	{
		// It threw before it had a session (while logging in): wait, as after a failed login
		agent.available_at_ms = std::max(agent.available_at_ms, now + m_context.config.population.failure_cooldown_ms);
		bench_if_faulty(agent, now);
		return;
	}
	if (agent.session->finished())
	{
		on_session_end(agent, now);   // it threw on the way out: finish the bookkeeping here so the session does not linger
		return;
	}

	if (agent.faults.size() < faults_before_logout)
	{
		agent.recovering = true;
		return;
	}
	if (agent.session->current_state() == bot_session::state::in_game)
	{
		hb::logger::warn<hb::log_channel::sessions>("{}: {} faults in an hour; logging it out where it stands", account, agent.faults.size());
		agent.fault_logout = true;
		agent.session->request_logout();
		return;
	}
	// Still throwing while it logs out (or logs in): close it
	agent.session->abandon(std::format("{} faults in an hour, the last while {}", agent.faults.size(),
		agent.session->current_state() == bot_session::state::logging_out ? "logging out" : "logging in"));
	on_session_end(agent, now);
}

void bot_population::run_agent(bot_agent& agent, bot_time now)
{
	bot_session& session = *agent.session;
	session.update();
	if (session.finished())
	{
		on_session_end(agent, now);
		return;
	}
	// Hit during its own logout's wait: the logout task answers it (fights back or walks away) and asks again. Not for a forced or
	// fault logout, which ask again every tick or must not run the task. The hurt mark is kept for escape.attacker_memory_ms and
	// re-checked each tick, so an attacker's entry that lands after the HP notify still counts (HH-0694); poison, which no NPC
	// stamps, only restarts the wait
	if (session.current_state() == bot_session::state::logging_out &&
		session.logout_hurt_pending(now, m_context.config.escape.attacker_memory_ms) && agent.logout_assigned && agent.task &&
		!m_forced && !agent.fault_logout && agent.task->answers_hit(session, now))
	{
		session.resume_after_hurt();
	}
	// A hostile unit's zone reaches it during its own logout's wait (HH-0695): the task steps out of it and asks again
	if (session.current_state() == bot_session::state::logging_out && agent.logout_assigned && agent.task && !m_forced && !agent.fault_logout)
	{
		agent.brain->update_hazards(session, now);
		if (agent.task->leaves_hazard(session)) session.resume_after_hurt();
	}
	if (session.current_state() != bot_session::state::in_game) return;
	if (agent.fault_logout)
	{
		session.request_logout();   // a death cancelled the logout the faults asked for: ask again
		return;
	}
	if (!agent.online_since_ms)
	{
		agent.online_since_ms = now;
		++m_entered;
		m_invites.note_bot(session.character_name());
	}
	const auto brain_start = std::chrono::steady_clock::now();
	if (agent.last_update_at) perf().note_update_gap(brain_start - *agent.last_update_at);
	agent.last_update_at = brain_start;
	agent.brain->update(session, now);
	perf().note_brain_update(std::chrono::steady_clock::now() - brain_start);
	const bool fighting = agent.task && agent.task->busy_fighting();
	// No stat request goes out while a probe is in flight (HH-0777): its answer would land in a stats probe's read-back, and the probe's
	// SettingFailed would read as the brain's own refusal
	if (stat_spending_allowed(agent.probes && agent.probes->in_flight())) agent.brain->update_stats(session, fighting, now);
	agent.brain->update_survival(session, fighting, now);
	agent.brain->update_loadout(session, fighting, now);
	agent.brain->update_hazards(session, now);
	// A finder held by its pair or running a probe leaves its trades, party and chat alone (HH-0780): the trade driver would cancel or
	// confirm a probe's trade window as its own
	if (!agent.probes || !(agent.probes->in_flight() || pairing().holds(session.account())))
	{
		agent.brain->update_social(session, m_context.chat, social_spot(agent), fighting, agent.leaving, now, m_invites);
	}
	// A citizen's home is its town, whatever its number says (one that joined the other town before HH-0665 would be recalled from it)
	if (const std::string side = session.character().side(); side != "none" && side != agent.home_town)
	{
		hb::logger::log<hb::log_channel::sessions>("{}: a citizen of {}; home town {} -> {}", session.account(), side, agent.home_town, side);
		agent.home_town = side;
	}
	if (agent.finder != finder_role::none && !agent.finder_checked && agent.brain->character_known()) check_finder(agent, session);
	// A probe starts only outside a fight; one in flight is driven to its verdict either way
	if (agent.probes)
	{
		// One starts only while the bot stands still (no walk under way), so its tile holds for the read-back (HH-0761), nor while its task
		// waits on an answer (an errand's sale already on the wire would land in the probe's window) or a stat request is out (HH-0777)
		const bool walking = session.navigation().status() == task_status::running;
		const bool awaiting = agent.task && agent.task->awaiting_reply();
		pair_finder(agent, session, fighting, awaiting, now);
		if (agent.probes->in_flight() || probe_may_start(fighting, walking, awaiting, agent.brain->stat_request_out()))
		{
			run_probes(agent, session, now);
		}
		else
		{
			agent.probes->settle(now);
		}
		pairing().after_probe(session.account(), agent.probes->in_flight(), now);
		// A persistent proof is confirmed by a relog: the finder leaves the proper way, and is back first as it is held online
		if (agent.probes->wants_relog() && !agent.leaving)
		{
			agent.leaving = true;
			hb::logger::log<hb::log_channel::sessions>("{}: leaving to confirm a probe's proof by a relog", session.account());
		}
	}
	if (agent.leave_at_ms && reached(now, *agent.leave_at_ms))
	{
		agent.leave_at_ms.reset();
		agent.leaving = true;
		hb::logger::log<hb::log_channel::sessions>("{}: leaving (drain); finishing its {} task first", session.account(),
			agent.task ? agent.task->name() : "next");
	}

	task_context context{session, m_context.world, m_context.config, agent.home_town, agent.random, *agent.brain, m_context.data};
	if (!agent.task)
	{
		if (agent.next_task_at_ms && !reached(now, *agent.next_task_at_ms)) return;   // backing off after a failed task
		agent.next_task_at_ms.reset();
		if (agent.recovering && !agent.leaving)
		{
			agent.task = agent.brain->recovery_task(context, fault_wander_ms);
		}
		else
		{
			agent.task = choose_task(context, agent.leaving);
			agent.logout_assigned = agent.task->name() == "logout";   // a leaving bot may rest first (HH-0666)
		}
		note_decision(agent);
		agent.recovering = false;
	}
	else if (agent.brain->wants_escape(session, *agent.task, now))
	{
		// Losing a fight: whatever it was doing, it runs (a leaving bot too; its logout is chosen again afterwards)
		if (session.navigation().status() == task_status::running) session.navigation().cancel();
		agent.brain->social_escape(session, m_context.chat, now);
		drop_task(agent, now, true);
		agent.task = agent.brain->escape_task(context);
		agent.logout_assigned = false;
		note_decision(agent);
		if (agent.probes && m_probe_board) agent.probes->interrupt(session.account(), *m_probe_board, "an escape took over the task", now);
		pairing().release(session.account(), "an escape took over the task", true, now);
	}
	// A paired finder starts no fight (HH-0779: an enemy-side partner is lawful prey, and its hit would read as the probe's); it still answers
	else if (auto pvp = agent.brain->pvp_step(context, *agent.task, agent.leaving || pairing().holds(session.account()), m_invites, now))
	{
		// A player's fight (HH-0672): answered or started (a fight it starts only at a safe point), or run from; the task in hand is dropped
		// as for an escape (a leaving bot's logout is chosen again afterwards)
		if (session.navigation().status() == task_status::running) session.navigation().cancel();
		agent.brain->social_escape(session, m_context.chat, now);
		drop_task(agent, now, pvp->name() == "escape");
		agent.task = std::move(pvp);
		agent.logout_assigned = false;
		note_decision(agent);
		if (agent.probes && m_probe_board) agent.probes->interrupt(session.account(), *m_probe_board, "a player's fight took over the task", now);
		pairing().release(session.account(), "a player's fight took over the task", true, now);
	}
	else if (agent.brain->hazard_step_aside(session, *agent.task, now))
	{
		// A hostile unit it will not fight presses it (HH-0695): the task in hand is dropped, and a defence walks it out of the unit's zone.
		// A walk planned through the zone (no way round) has its goals refused a while, so the next task is not sent the same way in again
		session.navigation().refuse_goals();
		if (session.navigation().status() == task_status::running) session.navigation().cancel();
		drop_task(agent, now, false);
		agent.task = hunt_task::defend(context);
		note_decision(agent);
		if (agent.probes && m_probe_board) agent.probes->interrupt(session.account(), *m_probe_board, "a hostile zone took over the task", now);
		pairing().release(session.account(), "a hostile zone took over the task", true, now);
	}
	else if (agent.leaving && !agent.logout_assigned)
	{
		agent.task->request_stop();
	}
	else if (agent.task->name() == "hunt" && !agent.task->busy_fighting() && agent.brain->errand_urgent(session, agent.home_town, now))
	{
		// A full bag or a broken weapon (HH-0667): the hunt ends at its next safe point and the brain sends it to town
		agent.task->request_stop();
	}
#ifndef NDEBUG
	maybe_inject_fault(agent, now);
#endif

	// While a finder's probe is in flight its task holds (no errand sale or purchase, no withdrawal, no walk of its own lands in the probe's
	// read-back window, HH-0761). The escape, pvp and hazard switches above still run, and a hit ends the probe (inconclusive); a probe lasts
	// at most exploit.probe_max_ms
	if (agent.probes && agent.probes->in_flight()) return;
	if (pairing().holds(session.account())) return;   // HH-0779: a paired finder stands where its pair put it (bot_exploit_pairing.h)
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
	drop_task(agent, now);   // a failed hunt may still hold its visit
}

#ifndef NDEBUG
void bot_population::maybe_inject_fault(bot_agent& agent, bot_time now)
{
	constexpr bot_time first_ms = 20000;   // the first throw this long into a session,
	constexpr bot_time every_ms = 70000;   // ... then one every this long (past the 60 s wander)
	if (m_fault_bot != agent.number) return;
	if (!agent.next_fault_ms) agent.next_fault_ms = now + first_ms;
	if (!reached(now, *agent.next_fault_ms)) return;
	agent.next_fault_ms = now + every_ms;
	throw std::runtime_error("injected fault (--inject-fault, a Debug build test)");
}
#endif

void bot_population::on_task_failed(bot_agent& agent, bot_time now)
{
	const bot_session& session = *agent.session;
	const population_settings& pop = m_context.config.population;
	++m_task_failures[std::format("{}: {}", agent.task->name(), agent.task->failure())];
	++agent.task_failures;
	agent.next_task_at_ms = now + std::min<bot_time>(static_cast<bot_time>(pop.task_retry_ms) * agent.task_failures, pop.task_retry_max_ms);
	think(thought_kind::plan, session.account(), std::format("{} task failed ({} in a row): {}", agent.task->name(), agent.task_failures,
		agent.task->failure()), hb::logger::level::warn, hb::log_channel::sessions);
	if (agent.task_failures == pop.max_task_failures && !agent.leaving)
	{
		// One line, then the bot leaves the proper way instead of failing on and on
		report_candidate(session.account(), "task_failures", std::format("{} tasks failed in a row on {} ({},{}), the last {}: {}; the bot leaves",
			agent.task_failures, session.navigation().map_name(), session.navigation().position().x, session.navigation().position().y,
			agent.task->name(), agent.task->failure()), "why does this task keep failing here", hb::log_channel::sessions);
		agent.leaving = true;
	}
}

void bot_population::on_session_end(bot_agent& agent, bot_time now)
{
	const bot_session& session = *agent.session;
	m_deaths += session.deaths();
	if (agent.probes && m_probe_board)
	{
		// A lost connection with a probe in flight is a kick; a logout's end leaves it inconclusive
		if (session.current_state() == bot_session::state::failed) agent.probes->on_disconnect(session.account(), *m_probe_board, now);
		else agent.probes->abandon(session.account(), *m_probe_board);
	}
	drop_task(agent, now);   // before the brain's logout save, so an open visit is in the file
	try
	{
		agent.brain->on_logout(session, now);
	}
	catch (const std::exception& failure)
	{
		report_candidate(session.account(), "logout_throw", std::format("its brain threw at logout: {}", failure.what()), "is this a bug in the "
			"brain's logout save", hb::log_channel::sessions, hb::logger::level::error);
	}
	catch (...)
	{
		report_candidate(session.account(), "logout_throw", "its brain threw at logout (not a std::exception)", "is this a bug in the brain's logout "
			"save", hb::log_channel::sessions, hb::logger::level::error);
	}
	const int cooldown_s = std::clamp(m_context.config.population.relogin_cooldown_seconds, 0, 86400);
	if (session.current_state() == bot_session::state::done)
	{
		agent.consecutive_failures = 0;
		agent.available_at_ms = now + static_cast<bot_time>(cooldown_s) * 1000;
		if (!agent.online_since_ms)
		{
			++m_abandoned;
		}
		else if (session.closed_at_once())
		{
			// A disconnect probe closed it where its probe stood (HH-0780): no logout, so no building to count, and nothing to warn about
			think(thought_kind::plan, session.account(), std::format("its connection closed at once by a probe on {}, online {} s",
				session.logout_map(), (now - *agent.online_since_ms) / 1000), hb::logger::level::log, hb::log_channel::sessions);
		}
		else
		{
			const auto listed = town_buildings(m_context.config, agent.home_town);
			const bool inside = std::find(listed.begin(), listed.end(), session.logout_map()) != listed.end();
			++(inside ? m_logouts_inside : m_logouts_outside)[session.logout_map()];
			think(thought_kind::plan, session.account(), std::format("left on {} ({}), home {}, after {:.1f} s untouched, online {} s, deaths {}",
				session.logout_map(), inside ? "a listed building" : "NOT a listed building", agent.home_town, session.logout_stood_ms() / 1000.0,
				(now - *agent.online_since_ms) / 1000, session.deaths()), inside ? hb::logger::level::log : hb::logger::level::warn,
				hb::log_channel::sessions);
		}
	}
	else
	{
		++m_failures[session.failure_reason()];
		const population_settings& pop = m_context.config.population;
		agent.consecutive_failures = std::min(agent.consecutive_failures + 1, pop.max_cooldown_steps);
		agent.available_at_ms = now + std::max(static_cast<bot_time>(pop.failure_cooldown_ms) * agent.consecutive_failures,
			static_cast<bot_time>(cooldown_s) * 1000);
	}
	bench_if_faulty(agent, now);
	clear_session(agent);
}

void bot_population::bench_if_faulty(bot_agent& agent, bot_time now)
{
	while (!agent.faults.empty() && reached(now, agent.faults.front() + fault_window_ms)) agent.faults.pop_front();
	if (agent.faults.size() < faults_before_logout) return;
	agent.available_at_ms = std::max(agent.available_at_ms, agent.faults.back() + fault_window_ms);
	agent.benched = true;
	hb::logger::warn<hb::log_channel::sessions>("{}: benched until its last fault is an hour old ({} faults in the last hour); "
		"back in {} min", agent.brain->knowledge().account(), agent.faults.size(), (agent.available_at_ms - now + minute_ms - 1) / minute_ms);
}

void bot_population::drop_task(bot_agent& agent, bot_time now, bool losing_fight) noexcept
{
	if (agent.task && agent.session)
	{
		try
		{
			task_context context{*agent.session, m_context.world, m_context.config, agent.home_town, agent.random, *agent.brain, m_context.data};
			agent.task->abandon(context, now, losing_fight);
		}
		catch (const std::exception& failure)
		{
			try
			{
				hb::logger::error<hb::log_channel::sessions>("bot {}: report candidate: its {} task threw while dropped: {}", agent.number,
					agent.task->name(), failure.what());
				file_report(agent.brain->knowledge().account(), "abandon_throw", std::format("its {} task threw while dropped: {}",
					agent.task->name(), failure.what()), "is this a bug in that task's abandon");
			}
			catch (...)
			{
				// Even the log line failed; dropping the task below is all that is left to do
			}
		}
		catch (...)
		{
			// Dropping the task below is all that is left to do
		}
	}
	agent.brain->shared().vacate();   // a hunt dropped before its visit opened still holds the spot it was sent to
	agent.task.reset();
}

void bot_population::clear_session(bot_agent& agent) noexcept
{
	try
	{
		thoughts().set_online(agent.brain->knowledge().account(), false);   // its ring is kept (HH-0698)
	}
	catch (...)
	{
		// Only the online flag of /bots is lost; clearing the session below must go on
	}
	try
	{
		// HH-0779: its pair lets go and its body (which holds the session) goes before the session does
		if (agent.session) pairing().forget(agent.session->account(), now_ms());
	}
	catch (...)
	{
		// Only the log line of the parting is lost
	}
	agent.session.reset();
	agent.task.reset();
	agent.leaving = false;
	agent.logout_assigned = false;
	agent.online_since_ms.reset();
	agent.last_update_at.reset();
	agent.last_decision_at.reset();
	agent.leave_at_ms.reset();
	agent.next_task_at_ms.reset();
	agent.next_fault_ms.reset();
	agent.recovering = false;
	agent.fault_logout = false;
	agent.task_failures = 0;
}

bot_population::counts bot_population::count(bool held_out) const
{
	counts result;
	for (const auto& agent : m_agents)
	{
		if (!agent->session || agent->session->finished() || (held_out && held_online(*agent))) continue;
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
	// The agent out of the game the longest that may log in now; held_only: among the finders held online
	const auto earliest = [this, now](bool held_only)
	{
		bot_agent* found = nullptr;
		for (auto& agent : m_agents)
		{
			if ((held_only && !held_online(*agent)) || agent->session || !reached(now, agent->available_at_ms)) continue;
			if (!found || agent->available_at_ms < found->available_at_ms) found = agent.get();
		}
		return found;
	};
	// A finder held online logs in first, whatever the target (HH-0757, d-199: always online); still at the login pace
	bot_agent* const held = earliest(true);
	if (!m_draining && (held || current.active() < target) && may_log_in(now))
	{
		bot_agent* const next = held ? held : earliest(false);
		if (next)
		{
			try
			{
				log_in(*next, now);
			}
			catch (const std::exception& failure)
			{
				on_agent_fault(*next, now, std::format("while logging in: {}", failure.what()));
			}
			catch (...)
			{
				on_agent_fault(*next, now, "while logging in: an exception that is not a std::exception");
			}
		}
	}
	// While draining every bot already has its own leave time
	if (!m_draining && current.active() > target && reached(now, m_next_leave_ms)) choose_leaver(now);
}

bot_time record_batch_login(const population_settings& settings, login_batch& batch, bot_time login_ms, double spacing_factor)
{
	const bot_time period_ms = std::max<bot_time>(std::llround(settings.login_batch_minutes * static_cast<double>(minute_ms)), 1);
	if (batch.count == 0 || login_ms >= batch.started_ms + period_ms)
	{
		batch.started_ms = login_ms;
		batch.count = 0;
	}
	++batch.count;
	const bot_time next_batch_ms = batch.started_ms + period_ms;
	if (batch.count >= settings.login_batch_size) return next_batch_ms;
	const bot_time spacing_ms = std::llround(settings.login_batch_spacing_seconds * 1000.0 * spacing_factor);
	return std::min(login_ms + spacing_ms, next_batch_ms);
}

bool bot_population::may_log_in(bot_time now)
{
	if (m_context.config.population.login_batch_size > 0) return reached(now, m_next_login_ms);
	const int per_minute = std::max(m_context.config.population.logins_per_minute, 1);
	while (!m_login_times.empty() && reached(now, m_login_times.front() + minute_ms)) m_login_times.pop_front();
	return static_cast<int>(m_login_times.size()) < per_minute && reached(now, m_next_login_ms);
}

void bot_population::log_in(bot_agent& agent, bot_time now)
{
	if (agent.benched)
	{
		hb::logger::log<hb::log_channel::sessions>("{}: back from the bench; its fault count starts again", agent.brain->knowledge().account());
		agent.benched = false;
		agent.faults.clear();
	}
	agent.brain->on_login();
	const std::string& account = agent.brain->knowledge().account();
	thoughts().set_online(account, true);
	keep_thought(thought_kind::plan, account, std::format("logs in (session {}, home town {})", agent.brain->knowledge().sessions(),
		agent.home_town));
	agent.session = std::make_unique<bot_session>(m_context, agent.number, agent.brain->build());
	agent.finder_checked = false;
	// A probe left in flight by a session that ended without on_session_end (the fault paths) does not carry into this one
	if (agent.probes && m_probe_board) agent.probes->abandon(account, *m_probe_board);
	attach_probes(agent);
	agent.session->start();
	const population_settings& wave = m_context.config.population;
	if (wave.login_batch_size > 0)
	{
		m_next_login_ms = record_batch_login(wave, m_login_batch, now, std::uniform_real_distribution<double>(0.5, 1.5)(m_random));
	}
	else
	{
		m_login_times.push_back(now);
		const int spacing = static_cast<int>(minute_ms) / std::max(wave.logins_per_minute, 1);
		m_next_login_ms = now + static_cast<bot_time>(std::uniform_int_distribution<int>(spacing / 2, spacing * 3 / 2)(m_random));
	}
	++m_logins;
}

void bot_population::choose_leaver(bot_time now)
{
	std::vector<bot_agent*> candidates;
	for (auto& agent : m_agents)
	{
		if (agent->session && !agent->leaving && !held_online(*agent) && agent->session->current_state() == bot_session::state::in_game)
		{
			candidates.push_back(agent.get());
		}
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

bot_agent& bot_population::agent_of(int number)
{
	return *m_agents[static_cast<std::size_t>(number - m_context.config.accounts.start)];
}

bool bot_population::held_online(const bot_agent& agent) const
{
	return agent.finder != finder_role::none && m_context.config.exploit.keep_online;
}

void bot_population::assign_finder(bot_agent& agent, finder_role role)
{
	agent.finder = role;
	agent.brain->set_stays_traveller(role == finder_role::traveller);
	agent.probes = role == finder_role::none ? nullptr : std::make_unique<probe_runner>(m_context.config.exploit, make_live_probes(m_context.config.exploit));
	attach_probes(agent);
}

void bot_population::check_finder(bot_agent& agent, const bot_session& session)
{
	agent.finder_checked = true;
	const std::string side = session.character().side();
	if (finder_role_fits(agent.finder, side)) return;

	const finder_role role = agent.finder;
	if (agent.probes && m_probe_board) agent.probes->abandon(session.account(), *m_probe_board);
	pairing().release(session.account(), "the bot lost its finder role", false, now_ms());
	assign_finder(agent, finder_role::none);
	agent.finder_rejected = true;
	const int next = next_finder(m_finders.order, role, [this](int number)
	{
		const bot_agent& candidate = agent_of(number);
		return candidate.finder == finder_role::none && !candidate.finder_rejected;
	});
	if (next != 0) assign_finder(agent_of(next), role);
	hb::logger::log<hb::log_channel::sessions>("{}: a {} character cannot be a {} finder; {}; finders now {}", session.account(), side,
		finder_role_name(role), next != 0 ? std::format("{} takes the role", bot_account_name(m_context.config.accounts, next)) : "no account is left "
		"to take the role", finder_split());
}

void bot_population::run_probes(bot_agent& agent, bot_session& session, bot_time now)
{
	if (!m_probe_board) return;
	if (!session.server_allows_probes())
	{
		// A proof left waiting for its relog still ends on time, gate or not
		agent.probes->expire_relog(session.account(), *m_probe_board, now);
		if (!m_probe_gate_logged)
		{
			m_probe_gate_logged = true;
			hb::logger::error<hb::log_channel::sessions>("Exploit finders: the server's bot handshake did not allow probes (bots.allow_probes is "
				"off there); no probe runs and the finders play as regular bots (first seen on {})", session.account());
		}
		return;
	}
	session_probe_link link(session);
	balance_scans().tick(now);   // the balance probes' ready reads the runner's clock (HH-0776)
	agent.probes->update(link, *m_probe_board, now);
}

void bot_population::pair_finder(bot_agent& agent, bot_session& session, bool fighting, bool awaiting, bot_time now)
{
	probe_pairing& pairs = pairing();
	if (!pairs.enabled()) return;
	const std::string& account = session.account();
	const bool available = session.server_allows_probes() && !agent.leaving && !fighting && !awaiting && !agent.probes->awaiting_relog()
		&& (pairs.holds(account) || !agent.probes->in_flight());
	pairs.offer(pairs.body_for(session, agent.finder, now), available, now);
	agent.probes->set_exclusive(pairs.exclusive_for(account));
	// The meet walk replaced whatever its task was walking to: a bot let go takes a fresh task
	if (pairs.take_released(account)) drop_task(agent, now);
}

std::string bot_population::finder_split() const
{
	int aresden = 0;
	int elvine = 0;
	int traveller = 0;
	for (const auto& agent : m_agents)
	{
		aresden += agent->finder == finder_role::aresden ? 1 : 0;
		elvine += agent->finder == finder_role::elvine ? 1 : 0;
		traveller += agent->finder == finder_role::traveller ? 1 : 0;
	}
	return std::format("{} aresden, {} elvine, {} traveller", aresden, elvine, traveller);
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

void bot_population::write_progress_rows(bot_time now)
{
	for (const auto& agent : m_agents)
	{
		if (!agent->session || !agent->online_since_ms) continue;
		const auto start_exp = agent->brain->session_start_exp();
		if (!start_exp) continue;   // the character is not known yet
		const bot_session& session = *agent->session;
		const bot_character& character = session.character();
		const bot_time online_ms = now - *agent->online_since_ms;
		const std::uint64_t total = m_context.data.total_exp(character.level, character.exp);
		const std::uint64_t earned = total > *start_exp ? total - *start_exp : 0;   // a death costs exp
		balance_scans().note_exp(session.account(), *agent->online_since_ms, total, now);   // balance.hourly_exp (HH-0776); inert unless exploit.enabled
		const double hours = static_cast<double>(online_ms) / 3600000.0;
		const double exp_per_hour = hours > 0.0 ? static_cast<double>(earned) / hours : 0.0;
		const hunt_counters& hunt = agent->brain->counters();
		const motion_stats& motions = session.navigation().total_stats();
		const stat_block& stats = character.stats;
		m_progress << std::format("{},{},{},{},{},{},{},{:.0f},{},{},{},{},{},{},{:.1f},{},{},{},{},{},{},{},{},{},{},{}/{}/{}/{}/{}/{}",
			(now - m_started_ms) / 1000,
			session.account(), session.character_name(), build_name(agent->brain->build()), character.level, character.exp,
			m_context.data.exp_to_next(character.level), exp_per_hour, character.gold(), session.navigation().map_name(), session.deaths(),
			online_ms / 1000, agent->task ? agent->task->name() : "none", hunt.kills, hours > 0.0 ? hunt.kills / hours : 0.0, hunt.items,
			hunt.items_left, hunt.courtesy_skips, motions.swings_sent, motions.pickups_sent,
			motions.rejected[hb::shared::action::motion_reject::too_fast], character.combat_mode_code(), character.bag_used(),
			character.location.empty() ? "?" : character.location, character.stat_points, stats.str, stats.vit, stats.dex, stats.intel, stats.mag,
			stats.chr);
		const survival_guard::counters& used = agent->brain->survival().used();
		m_progress << std::format(",{},{},{},{},{},{},{},{},{},{},{}", session.hp(), character.max_hp, character.hunger, character.poisoned ? 1 : 0,
			used.potions, used.food, used.cures, hunt.escapes, hunt.recalls, hunt.rests, agent->brain->knowledge().deaths().size());
		// The wielded weapon (0: fists) and its durability, -1 for fists
		const int weapon = equipped_weapon(m_context.data, character);
		const auto wielded = std::find_if(character.bag.begin(), character.bag.end(),
			[weapon](const item_slot& slot) { return weapon != 0 && slot.equipped && slot.item_id == weapon; });
		const int weapon_durability = wielded != character.bag.end() ? wielded->durability : -1;
		m_progress << std::format(",{},{},{},{},{},{},{},{}", hunt.errands, hunt.errands_failed, hunt.sold_gold, hunt.spent_gold, hunt.banked_gold,
			bank_gold(character), weapon, weapon_durability);
		// The spot it hunts last (HH-0669); its key's comma becomes a space so the column stays one
		const bot_brain::spot_view& spot = agent->brain->current_spot();
		std::string spot_key = spot.key.empty() ? "none" : spot.key;
		std::ranges::replace(spot_key, ',', ' ');
		m_progress << std::format(",{},{:.0f},{:.0f},{:.2f},{},{},{}\n", spot_key, spot.estimate, spot.learned_exp_per_hour, spot.learned_hours, spot.visits,
			hunt.idles, hunt.idle_seconds);
	}
	m_progress.flush();
}

void bot_population::finish_shared()
{
	if (!m_shared) return;
	m_shared->save_all(unix_seconds());
	m_shared->release();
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
