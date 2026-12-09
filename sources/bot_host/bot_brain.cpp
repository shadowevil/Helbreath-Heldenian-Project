// bot_brain.cpp: the brain skeleton: knowledge, build, decisions and the brain file. Notes: bot_brain.h.

#include "bot_brain.h"
#include "bot_game_data.h"
#include "bot_log_channels.h"
#include "bot_pack.h"
#include "bot_party.h"
#include "bot_planner.h"
#include "bot_pvp.h"
#include "bot_reports.h"
#include "bot_routes.h"
#include "bot_session.h"
#include "bot_spots.h"
#include "bot_stat_plan.h"
#include "bot_tasks.h"
#include "bot_tasks_hunt.h"
#include "bot_tasks_pvp.h"
#include "bot_tasks_survival.h"
#include "bot_tasks_errand.h"
#include "bot_tasks_town.h"
#include "bot_thoughts.h"
#include "log.h"
#include <algorithm>
#include <chrono>
#include <format>
#include <optional>
#include <vector>

namespace hb::bot_host
{

/// <summary>"+str 2 +vit 1": the stats a request adds.</summary>
static std::string describe_added(const stat_block& added)
{
	std::string text;
	for (int i = 0; i < stat_block::count; ++i)
	{
		if (added.value(i) > 0) text += std::format("{}+{} {}", text.empty() ? "" : " ", stat_name(i), added.value(i));
	}
	return text;
}

bot_brain::bot_brain(std::string account, int account_number, const bot_config& config, const game_data& data,
	std::filesystem::path knowledge_dir)
	: m_config(config)
	, m_data(data)
	, m_knowledge_dir(std::move(knowledge_dir))
	, m_knowledge(std::move(account), account_number, config.brain)
	, m_account_number(account_number)
	, m_shared(m_knowledge.account(), account_number)
	, m_random(static_cast<std::uint32_t>(account_number) ^ static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()))
	, m_social(account_number)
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
	m_stat_request.reset();
	m_spend_at_ms.reset();
	m_unspent_since_ms.reset();
	m_seen_level = 0;
	m_was_traveller = false;
	m_odd_location_warned = false;
	m_stat_refusals = 0;
	m_stat_capped = false;
	m_civil_trip_after_ms = 0;
	m_survival.reset();
	m_stamina_caster = {};
	m_stamina_retry_ms = 0;
	m_seen_deaths = -1;
	m_logout_rest_done = false;
	m_starving_warned = false;
	m_last_escape_ms.reset();
	m_burst = {};
	m_burst_damage = 0;
	m_burst_round = 0;
	m_burst_seen = 1.0;
	m_burst_episode = false;
	m_burst_quiet_since_ms.reset();
	m_unbeatable = {};
	m_escape_asked_until_ms.reset();
	m_escape_route_spot.reset();
	m_last_errand_ms.reset();
	m_errand_failed_ms.reset();
	m_rest_pause_until_ms = 0;
	m_cannot_carry_seen = 0;
	m_next_urgent_check_ms = 0;
	m_urgent_errand = false;
	m_food_run_failed = false;
	m_short_errands = 0;
	m_william_after_ms = 0;   // m_spot and m_last_good_spot are kept across the run's sessions
	m_last_visit.reset();
	m_visit_open = false;
	m_social.reset();
	m_casting = true;
	m_melee_linger_until_ms = 0;
	m_next_loadout_ms = 0;
	m_hands_release_slot = -1;
	m_unpaid_in_row = 0;
	m_recent_casts.clear();
	m_cast_backoff_until_ms = 0;
	m_study_refused_ms.reset();
	m_next_attack_check_ms = 0;
	m_attacker_id.reset();
	m_next_answer_ms = 0;
	m_next_pvp_scan_ms = 0;
	m_pvp_after_ms = 0;
	m_pvp_target_after.clear();
	m_attack_noted.clear();
	m_avoided.clear();
}

void bot_brain::update(const bot_session& session, bot_time now)
{
	const bot_character& character = session.character();
	if (!m_character_known && character.have_contents && character.have_items)
	{
		on_character_known(session, now);
	}
	if (m_character_known) record_citizenship(session);
	if (m_character_known && m_shared_store) point_shared(character);
	if (m_character_known && m_seen_deaths >= 0 && session.deaths() > m_seen_deaths) record_death(session, now);
	m_seen_deaths = session.deaths();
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
	thoughts().set_character(m_knowledge.account(), session.character_name());
	think(thought_kind::plan, m_knowledge.account(), std::format("'{}' known: {}", session.character_name(), character.summary()));
	settle_plan();
	m_seen_level = character.level;
	m_was_traveller = character.location == "NONE";
	note(session, now);
	m_knowledge.save(m_knowledge_dir);
}

const stat_plan& bot_brain::settle_plan()
{
	const auto& current = m_knowledge.plan();
	if (!current || current->build != m_knowledge.build())
	{
		const stat_plan plan = make_stat_plan(m_knowledge.build(), m_account_number, m_config.brain.seed, m_knowledge.traits());
		hb::logger::log<hb::log_channel::brain>("{}: stat plan {}: {}", m_knowledge.account(), current ? "replaced (its build changed)" : "chosen",
			plan.describe());
		m_knowledge.set_plan(plan);
	}
	return *m_knowledge.plan();
}

void bot_brain::record_citizenship(const bot_session& session)
{
	const bot_character& character = session.character();
	citizenship_record& record = m_knowledge.citizenship();
	if (character.side() == "none")
	{
		// Neither a traveller nor a town ("default": a request on the wrong map, by this host or anyone): once a session
		if (!character.location.empty() && character.location != "NONE" && !m_odd_location_warned)
		{
			m_odd_location_warned = true;
			report_candidate(m_knowledge.account(), "odd_location", std::format("the character's location is '{}', neither NONE nor a town",
				character.location), "did a citizenship request on the wrong map set it");
		}
		return;
	}
	if (record.location == character.location) return;
	const bool joined_now = m_was_traveller;   // a traveller when it logged in, a citizen now
	m_was_traveller = false;
	record.location = character.location;
	record.joined_level = joined_now ? character.level : 0;
	record.joined_unix = joined_now ? unix_seconds() : 0;
	record.refusals = 0;
	record.retry_after_unix = 0;
	hb::logger::log<hb::log_channel::brain>("{}: citizen of {} ({}), level {}, on {}", m_knowledge.account(), character.location,
		joined_now ? "joined now" : "already so", character.level, session.navigation().map_name());
	m_knowledge.save(m_knowledge_dir);
}

void bot_brain::update_stats(bot_session& session, bool fighting, bot_time now)
{
	if (!m_character_known) return;
	const bot_character& character = session.character();
	if (m_stat_request)
	{
		follow_stat_request(session, now);
		return;
	}
	const bool level_up = character.level > m_seen_level;
	m_seen_level = character.level;
	if (character.stat_points <= 0 || character.max_stat_value <= 0)
	{
		m_spend_at_ms.reset();
		m_unspent_since_ms.reset();
		m_stat_capped = false;
		return;
	}
	if (m_stat_capped)
	{
		if (character.stat_points <= m_capped_pool) return;
		m_stat_capped = false;   // the pool grew (a level-up): a stat may have room now
	}
	if (!m_unspent_since_ms) m_unspent_since_ms = now;
	const stats_settings& keys = m_config.stats;
	if (level_up && (!m_spend_at_ms || *m_spend_at_ms - now > keys.spend_after_level_up_max_ms))
	{
		m_spend_at_ms = now + paced(keys.spend_after_level_up_min_ms, keys.spend_after_level_up_max_ms);
	}
	if (!m_spend_at_ms) m_spend_at_ms = now + paced(keys.spend_after_login_min_ms, keys.spend_after_login_max_ms);

	// Nothing is planned or sent dead or out of the game; the clocks run on
	if (!stat_can_send(session.dead(), session.current_state() == bot_session::state::in_game)) return;

	// A player opens the stat window between fights, not in one; but nobody leaves points for ever (stats.spend_grace_seconds)
	const auto last_hit = session.last_hp_drop_ms();
	const bool busy = fighting || (last_hit && !reached(now, *last_hit + keys.quiet_after_hit_ms));
	if (!stat_spend_due(now, *m_spend_at_ms, *m_unspent_since_ms, keys.spend_grace_seconds, busy)) return;
	send_stat_batch(session, now);
}

void bot_brain::send_stat_batch(bot_session& session, bot_time now)
{
	const bot_character& character = session.character();
	const stat_plan& plan = settle_plan();
	const int pool = character.stat_points;
	const int batch = batch_points(pool, std::uniform_real_distribution<double>(0.0, 1.0)(m_random));
	stat_block added = allocate_points(plan, character.stats, batch, session.base_stat(), character.max_stat_value);
	// A slip puts points in other stats of the plan than the best (HH-0688): one for a bright bot, up to the whole batch for a new player
	const wits wit = mind();
	if (added.total() > 0 && wit.slips(m_random))
	{
		const stat_block moved = misplace_points(plan, character.stats, added, character.max_stat_value, wit.count(m_random, added.total()),
			m_random);
		if (moved != added)
		{
			wit.note(m_knowledge.account(), "stat_point", std::format("spends {} instead of {}", describe_added(moved), describe_added(added)));
			added = moved;
		}
	}
	m_spend_at_ms.reset();
	if (added.total() <= 0)
	{
		m_stat_capped = true;
		m_capped_pool = pool;
		report_candidate(m_knowledge.account(), "stat_cap", std::format("{} points but no stat can take one (cap {}: {})", pool,
			character.max_stat_value, character.stats.describe()), "is the stat plan or the server's max_stat_value wrong");
		return;
	}
	if (!session.send_level_up_settings(added)) return;   // left the game this tick: due again at once next time
	m_stat_request = stat_request{added, character.stats, character.settings_failed, now};
	hb::logger::log<hb::log_channel::brain>("{}: spends {} of {} points by its {} plan: {} (level {}, {})", m_knowledge.account(), added.total(),
		pool, build_name(plan.build), describe_added(added), character.level, character.stats.describe());
}

void bot_brain::follow_stat_request(const bot_session& session, bot_time now)
{
	const bot_character& character = session.character();
	const stat_request& request = *m_stat_request;
	if (character.stats == request.before + request.added)
	{
		stat_progress& progress = m_knowledge.progress();
		progress.spent = progress.spent + request.added;
		++progress.batches;
		hb::logger::log<hb::log_channel::brain>("{}: stats now {}, {} points left (plan spent {} in {} requests)", m_knowledge.account(),
			character.stats.describe(), character.stat_points, progress.spent.describe(), progress.batches);
		m_stat_request.reset();
		if (character.stat_points > 0)
		{
			m_spend_at_ms = now + paced(m_config.stats.spend_between_batches_min_ms, m_config.stats.spend_between_batches_max_ms);
			m_unspent_since_ms = now;
		}
		return;
	}
	const bool refused = character.settings_failed > request.failed_before;
	if (!refused && !reached(now, request.sent_ms + m_config.stats.stat_answer_timeout_ms)) return;
	++m_stat_refusals;
	++m_knowledge.progress().refused;
	const std::string fact = std::format("stat request {} {} (pool now {}, {}); refusal {} of {} this session", describe_added(request.added),
		refused ? "refused" : "unanswered", character.stat_points, character.stats.describe(), m_stat_refusals, m_config.stats.refusal_slow_after);
	if (m_stat_refusals <= m_config.stats.refusal_slow_after)
	{
		// Only the first few of a session are reports; it keeps asking again, but does not file the same fault every time
		hb::logger::warn<hb::log_channel::brain>("{}: report candidate: {}", m_knowledge.account(), fact);
		const std::string did = std::format("asked to add {}", describe_added(request.added));
		file_report(m_knowledge.account(), report_input{report_kind::game_bug, "refused:stat", fact, "is this rule known", did,
			refused ? "SettingFailed" : std::format("no answer within {} ms", m_config.stats.stat_answer_timeout_ms), {}});
		if (m_stat_refusals >= m_config.thoughts.refusals_to_ask)
		{
			ask(m_knowledge.account(), "refused:stat", [&] { return std::format("Refused {} times by the server: {} - is this rule known?",
				m_stat_refusals, fact); });
		}
	}
	m_stat_request.reset();
	// The pool the refusal re-sent is the server's: the next batch is planned from it, after a pause; never given up on
	const bot_time wait_ms = stat_retry_delay_ms(m_stat_refusals, m_config.stats);
	const bot_time retry_at = now + wait_ms;
	if (m_stat_refusals > m_config.stats.refusal_slow_after)
	{
		hb::logger::warn<hb::log_channel::brain>("{}: stat request {} again (refusal {}), the next try in {} s", m_knowledge.account(),
			refused ? "refused" : "unanswered", m_stat_refusals, wait_ms / 1000);
	}
	m_spend_at_ms = retry_at;
	m_unspent_since_ms = retry_at;
}

bot_time bot_brain::paced(bot_time low, bot_time high)
{
	const double scale = std::clamp(m_knowledge.traits().pause_scale, 0.1, 10.0);
	return static_cast<bot_time>(static_cast<double>(std::uniform_int_distribution<bot_time>(low, high)(m_random)) * scale);
}

void bot_brain::note_citizenship_refused(const task_context& context, std::string_view why)
{
	citizenship_record& record = m_knowledge.citizenship();
	++record.refusals;
	const std::int64_t backoff = std::min(citizenship_backoff_s << std::clamp(record.refusals - 1, 0, 10), citizenship_backoff_max_s);
	record.retry_after_unix = unix_seconds() + backoff;
	const bot_character& character = context.session.character();
	const std::string fact = std::format("citizenship request on {} not granted ({}; level {}, location {}); refusal {} in a row, next try in {} "
		"min", context.session.navigation().map_name(), why, character.level, character.location, record.refusals, backoff / 60);
	hb::logger::warn<hb::log_channel::brain>("{}: report candidate: {}", m_knowledge.account(), fact);
	file_report(m_knowledge.account(), report_input{report_kind::game_bug, "refused:citizenship", fact, "is this rule known",
		std::format("asked for citizenship on {} at level {}", context.session.navigation().map_name(), character.level), why, {}});
	if (record.refusals >= m_config.thoughts.refusals_to_ask)
	{
		ask(m_knowledge.account(), "refused:citizenship", [&] { return std::format("Refused {} times by the server: {} - is this rule known?",
			record.refusals, fact); });
	}
	m_knowledge.save(m_knowledge_dir);
}

void bot_brain::note_citizenship_trip_failed(std::string_view why)
{
	m_civil_trip_after_ms = now_ms() + trip_backoff_ms;
	hb::logger::warn<hb::log_channel::brain>("{}: city hall trip failed ({}); no other this session for {} min", m_knowledge.account(), why,
		trip_backoff_ms / 60000);
}

survival_view bot_brain::view_of(const bot_session& session, bool fighting) const
{
	return survival_view_of(m_data, session.character(), m_knowledge.build() == build_kind::mage, fighting,
		threat_round(session, m_data, now_ms(), m_config.escape.attacker_memory_ms), m_burst_damage, m_burst_round);
}

void bot_brain::attach_shared(shared_store* store, std::string home_town)
{
	m_shared_store = store;
	m_home_town = std::move(home_town);
}

void bot_brain::point_shared(const bot_character& character)
{
	const std::string side = character.side();
	const std::string& faction = side != "none" ? side : m_home_town;
	if (faction != m_pool_faction)
	{
		m_pool_faction = faction;
		m_shared.set_pool(m_shared_store->pool(faction));
	}
	m_shared.set_player(character.level, m_knowledge.build());
}

void bot_brain::update_hazards(bot_session& session, bot_time now)
{
	if (!reached(now, m_next_hazard_ms)) return;
	m_next_hazard_ms = now + hazard_refresh_ms;
	const hazard_settings& rules = m_config.hazard;
	const bot_character& character = session.character();
	const int own_side = side_number(character.side());
	const bool criminal = character.pk_count > 0;
	navigator& nav = session.navigation();
	const tile_pos self = nav.position();
	const std::string map = nav.map_name();
	m_hazards.clear();
	for (const seen_entity* npc : nav.view().npcs())
	{
		const npc_info* info = m_data.npc(npc->config_id);
		if (!info)
		{
			// The throttle is checked before the question is put together: this runs every hazard_refresh_ms
			ask(m_knowledge.account(), "unknown_npc", [&]
			{
				return std::format("Sees NPC config {} (id {}) at ({},{}) on {} that world.db does not know, so it cannot judge it - is world.db "
					"behind the server?", npc->config_id, npc->id, npc->tile.x, npc->tile.y, nav.map_name());
			});
			continue;
		}
		if (!hostile_unit(*info, own_side, criminal)) continue;
		const int radius = hazard_reach(*info, rules.margin_tiles, rules.keep_out_of_notice);
		auto read = std::find_if(m_hazard_reads.begin(), m_hazard_reads.end(), [npc](const hazard_read& known)
		{
			return known.id == npc->id && known.life == npc->life;
		});
		if (read == m_hazard_reads.end())
		{
			// One read of its zone while it stays in view: a slip reads it short (HH-0688)
			const wits wit = mind();
			const int judged = judged_radius(radius, std::min(info->attack_range + 1, radius), wit, m_random, m_config.hazard.reach_slip_mild);
			if (judged != radius) wit.note(m_knowledge.account(), "hazard", std::format("reads the zone of {} ({}) as {} tiles, not {}", info->name, npc->id, judged, radius));
			think(thought_kind::hazard, m_knowledge.account(), std::format("sees {} ({}) at ({},{}), hostile: keeps {} tiles off", info->name, npc->id,
				npc->tile.x, npc->tile.y, judged), hb::logger::level::debug);
			m_shared.hazard(nav.map_name(), npc->tile.x, npc->tile.y, npc->config_id, radius);
			m_hazard_reads.push_back({npc->id, npc->life, judged, now});
			read = m_hazard_reads.end() - 1;
		}
		read->seen_ms = now;
		// Walking at it from anywhere near its zone counts, not only from the pack's closing radius
		pack_settings closing = m_config.pack;
		closing.closing_radius_tiles = read->radius + rules.closing_buffer_tiles;
		m_hazards.push_back({npc->id, npc->config_id, npc->tile, read->radius, closing_in(*npc, self, now, closing)});
	}
	std::erase_if(m_hazard_reads, [now](const hazard_read& known) { return known.seen_ms != now; });
	nav.set_hazards(m_hazards);
	// Every monster feeds the threat memory (HH-0788), the hostile-unit rule above leaving the monsters out
	update_threats(character, nav.cast_frames_ms(), nav.view(), map, now);
	m_places.look(map, self, sights_of(session, now), m_config.explore, now);
}

std::vector<place_sight> bot_brain::sights_of(const bot_session& session, bot_time now)
{
	const bot_character& character = session.character();
	const navigator& nav = session.navigation();
	const world_view& view = nav.view();
	std::vector<place_sight> sights;
	for (const seen_entity* npc : view.npcs())
	{
		const npc_info* info = npc->config_id >= 0 ? m_data.npc(npc->config_id) : nullptr;
		if (!info || info->exp_max <= 0 || info->hp_max <= 0) continue;   // a monster, as the threat memory counts one
		sights.push_back({npc->tile, false, judge_kind(character, nav.cast_frames_ms(), npc->config_id, now).lethal, false});
	}
	// Hostile: the 2.20 rules would let them hit it here (pvp_verdict_of, as player_attacker reads a caster), so a traveller is hostile
	// to no one outside a fight zone unless they are criminals
	const map_info* map = m_data.world().find_map(nav.map_name());
	const pvp_fighter self = self_fighter(session);
	for (const seen_entity* player : view.players())
	{
		const bool hostile = pvp_verdict_of(fighter_of(*player), self, map, in_own_party(session, *player)) != pvp_verdict::refused;
		sights.push_back({player->tile, true, false, hostile});
	}
	return sights;
}

place_expectation bot_brain::expect_spot(const bot_session& session, const hunting_spot& spot, bot_time now)
{
	const bot_character& character = session.character();
	const bot_time cast_frames_ms = session.navigation().cast_frames_ms();
	const place_counts prior = spot_prior(spot, [&](int config_id) { return judge_kind(character, cast_frames_ms, config_id, now).lethal; });
	return m_places.expect(spot.map, spot_area(spot, m_config.hunt.crowd_radius_tiles), prior, m_config.explore, now);
}

place_present bot_brain::present_at_spot(const bot_session& session, const hunting_spot& spot, bot_time now)
{
	const navigator& nav = session.navigation();
	if (nav.map_name() != spot.map) return {};
	return present_in(spot_area(spot, m_config.hunt.crowd_radius_tiles), nav.position(), sights_of(session, now));
}

void bot_brain::note_crowd_leave(const hunting_spot& spot, bot_time now)
{
	m_crowd_cool_offs.note_for(spot.key(), now, static_cast<bot_time>(m_config.explore.crowd_cool_off_seconds) * 1000);
}

double bot_brain::expected_players(const hunting_spot& spot, bot_time now) const
{
	return m_places.expect(spot.map, spot_area(spot, m_config.hunt.crowd_radius_tiles), {}, m_config.explore, now).counts.players;
}

void bot_brain::update_threats(const bot_character& character, bot_time cast_frames_ms, const world_view& view, std::string_view map, bot_time now)
{
	m_threats.feed(map, view, m_data, [&](int config_id)
	{
		const kind_verdict verdict = judge_kind(character, cast_frames_ms, config_id, now);
		return threat_judgement{verdict.lethal, verdict.gated};
	}, m_config.risk, now);
}

bool bot_brain::refuses_rested(const bot_session& session, int config_id, bot_time now)
{
	return judge_kind(session.character(), session.navigation().cast_frames_ms(), config_id, now).refused;
}

bot_brain::kind_verdict bot_brain::judge_kind(const bot_character& character, bot_time cast_frames_ms, int config_id, bot_time now)
{
	// Before its stats came (max HP 0) every kind would read lethal: nothing is judged, nor cached
	if (!m_character_known || character.max_hp <= 0) return {};
	if (reached(now, m_lethal_judged_ms + m_config.travel.route_shun_refresh_ms))
	{
		m_lethal_verdicts.clear();
		m_lethal_judged_ms = now;
	}
	if (const auto known = m_lethal_verdicts.find(config_id); known != m_lethal_verdicts.end()) return known->second;
	const npc_info* info = m_data.npc(config_id);
	kind_verdict verdict;
	if (info)
	{
		// Judged rested, as the map rule judges a kind: what it would not fight at full HP. The casting mode is the one the hunt last set
		// (casting), read without moving it
		const weapon_arm arm = weapon_of(m_data, character);
		fighter me;
		me.level = character.level;
		me.hp = me.max_hp = character.max_hp;
		me.damage_per_swing = arm.damage;
		me.swing_ms = arm.swing_ms + (hunt_task::swing_jitter_min_ms + hunt_task::swing_jitter_max_ms) / 2;
		me.caution = m_knowledge.traits().caution;
		const magic_settings& magic = m_config.magic;
		const bool by_spell = m_casting && reached(now, m_cast_backoff_until_ms) && is_caster(m_data, character, m_knowledge.build());
		const bot_time cast_cycle = landed_cast_cycle_ms(magic, cast_cycle_ms(magic, cast_frames_ms), cast_interrupt_share());
		const int potion_mp = by_spell ? mana_in_potions(m_data, character) : 0;
		verdict.refused = refuses_as_judged(magic, m_data, character, *info, m_knowledge.monster(config_id), me, by_spell, cast_cycle, potion_mp);
		// Lethal also when it out-hits the bot or out-casts it rested (the map rule's judges, HH-0783, HH-0773), its prey gate applied;
		// gated when only the gate's hit rule makes it so, which a hunt with the gate dropped fights (bot_spots.cpp, set_prey_gate)
		fighter gated = me;
		apply_prey_gate(gated, m_config.travel);
		const auto monster = [this](int kind) { return m_knowledge.monster(kind); };
		const bool out_cast = out_casts(*info, gated, monster, caster_fit(magic, m_data, character, gated, cast_cycle, cast_frames_ms,
			count_for(m_data, character, item_use::health), is_caster(m_data, character, m_knowledge.build())));
		const bool lethal_ungated = verdict.refused || out_cast || out_hits(*info, me);
		verdict.lethal = lethal_ungated || out_hits(*info, gated);
		verdict.gated = verdict.lethal && !lethal_ungated;
	}
	m_lethal_verdicts.emplace(config_id, verdict);
	return verdict;
}

bool bot_brain::hazard_step_aside(const bot_session& session, const bot_task& task, bot_time now)
{
	const std::string_view name = task.name();
	if (name == "hunt" || name == "defend" || name == "escape" || name == "pvp" || name == "logout" || name == "civil_right") return false;
	if (!reached(now, m_step_aside_after_ms)) return false;
	const hazard_zone* zone = pressing_hazard(m_hazards, session.navigation().position(), m_config.hazard.closing_buffer_tiles);
	if (!zone) return false;
	m_step_aside_after_ms = now + m_config.hazard.step_aside_cooldown_ms;
	const npc_info* info = m_data.npc(zone->config_id);
	think(thought_kind::hazard, m_knowledge.account(), std::format("leaves its {} task: {} ({}) at ({},{}) is {}; steps aside", name,
		info ? info->name : "a hostile unit", zone->id, zone->centre.x, zone->centre.y, zone->closing ? "closing in" : "too near"));
	return true;
}

void bot_brain::update_social(bot_session& session, const chat_book& book, std::string_view spot, bool fighting, bool leaving, bot_time now,
	invite_board& invites)
{
	if (!m_character_known || session.dead()) return;
	m_social.update(session, m_config, m_data, book, social_traits(), mind(), spot, fighting, leaving, now, m_hunt_danger, invites);
}

void bot_brain::social_escape(bot_session& session, const chat_book& book, bot_time now)
{
	m_social.on_escape(session, m_config, m_data, book, social_traits(), mind(), now);
}

personality bot_brain::social_traits() const
{
	personality traits = m_knowledge.traits();
	traits.build = m_knowledge.build();
	return traits;
}

void bot_brain::update_survival(bot_session& session, bool fighting, bot_time now)
{
	if (!m_character_known) return;
	const bot_time memory_ms = m_config.escape.attacker_memory_ms;
	// Chased on a walk is fighting for its potions (HH-0701: a leaving mage drank nothing and ran itself to 0 SP)
	const bool pressed = items_as_fighting(fighting, !fighting && under_attack(session, m_data, now, memory_ms));
	const int threat = threat_round(session, m_data, now, memory_ms);
	update_burst(session, threat, now);
	// A road drinker on a long walk, out of a fight, takes a revitalizing potion when its SP runs low (HH-0718)
	const navigator& nav = session.navigation();
	const bot_character& character = session.character();
	const bool road_potion = !pressed && road_potion_due(m_config.travel, m_knowledge.traits().road_stamina_potions, nav.can_hold_steps(),
		static_cast<int>(nav.steps_left()), character.sp, character.max_sp, count_for(m_data, character, item_use::stamina));
	m_survival.update(session, m_data, m_knowledge.traits(), m_config.escape, m_knowledge.build() == build_kind::mage, pressed, threat, m_burst_damage, m_burst_round,
		m_random, now, mind(), road_potion);
	update_stamina_cast(session, pressed, threat, now);
}

void bot_brain::update_stamina_cast(bot_session& session, bool pressed, int threat, bot_time now)
{
	if (m_knowledge.build() != build_kind::mage) return;
	if (session.dead())
	{
		m_stamina_caster = {};   // a death ends the cast
		session.navigation().hold_steps(false);
		return;
	}
	navigator& nav = session.navigation();
	const magic_settings& magic = m_config.magic;
	const bool threatened = pressed || threat > 0 || m_burst_damage > 0
		|| pressing_hazard(m_hazards, nav.position(), m_config.hazard.closing_buffer_tiles) != nullptr;
	if (m_stamina_caster.active())
	{
		// The claim on the walk is lost (the task ended or a new one began, or it can no longer stand still): the cast ends without
		// touching the navigator's precast, which may be a task caster's now
		if (m_stamina_caster.holding() && (!nav.steps_held() || !nav.can_hold_steps()))
		{
			const magic_info* lost = m_data.magic(m_stamina_caster.magic_id());
			m_stamina_caster.forget();
			nav.hold_steps(false);
			m_stamina_retry_ms = now + static_cast<bot_time>(magic.stamina_retry_seconds) * 1000;
			hb::logger::log<hb::log_channel::brain>("{}: stamina cast of {} dropped: its walk ended", m_knowledge.account(), lost ? lost->name : "?");
			return;
		}
		// A threat before the release gives the cast up: the walk goes on (or the bot answers the hit); the precast dropped is its own
		const cast_outcome outcome = threatened && m_stamina_caster.holding() ? m_stamina_caster.abandon(session)
			: m_stamina_caster.update(session, magic, m_random, now);
		if (!m_stamina_caster.holding()) nav.hold_steps(false);   // released, ended or given up: the walk goes on
		if (outcome == cast_outcome::none || outcome == cast_outcome::released) return;
		const magic_info* spell = m_data.magic(m_stamina_caster.magic_id());
		hb::logger::log<hb::log_channel::brain>("{}: stamina cast of {} {}", m_knowledge.account(), spell ? spell->name : "?", cast_outcome_name(outcome));
		const int wait_seconds = outcome == cast_outcome::refused || outcome == cast_outcome::unpaid ? magic.cast_backoff_seconds
			: outcome == cast_outcome::abandoned || outcome == cast_outcome::interrupted ? magic.stamina_retry_seconds : 0;
		if (wait_seconds > 0) m_stamina_retry_ms = now + static_cast<bot_time>(wait_seconds) * 1000;
		return;
	}
	const bot_character& character = session.character();
	if (threatened || !reached(now, m_stamina_retry_ms) || !nav.can_hold_steps() || !hands_free_for_casting(m_data, character)) return;
	const std::optional<int> spell_id = stamina_to_cast(magic, m_data, character, threatened);
	if (!spell_id) return;
	nav.hold_steps(true);
	if (!m_stamina_caster.begin(session, m_data, *spell_id, nav.position(), nav.view().own_id(), now))
	{
		nav.hold_steps(false);
		return;
	}
	const magic_info* spell = m_data.magic(*spell_id);
	hb::logger::log<hb::log_channel::brain>("{}: stamina cast: {} on itself on its way at sp {}/{} mp {}/{}", m_knowledge.account(), spell ? spell->name : "?",
		character.sp, character.max_sp, character.mp, character.max_mp);
}

void bot_brain::update_burst(const bot_session& session, int threat, bot_time now)
{
	const escape_settings& rules = m_config.escape;
	m_burst = burst_read_of(session, m_data, now, threat, m_config);
	if (!burst_armed(m_burst, rules))
	{
		m_burst_damage = 0;
		m_burst_round = 0;
		// The episode (and its slip roll) ends only after a window without a burst, so a burst that flickers does not roll again
		if (!m_burst_quiet_since_ms) m_burst_quiet_since_ms = now;
		if (m_burst_episode && reached(now, *m_burst_quiet_since_ms + rules.burst_window_ms))
		{
			m_burst_episode = false;
			m_burst_seen = 1.0;
		}
		return;
	}
	m_burst_quiet_since_ms.reset();
	if (!m_burst_episode)
	{
		// One read of a burst as it starts: a slip sees three quarters of it (a bright bot) down to none (a new player)
		m_burst_episode = true;
		const wits wit = mind();
		m_burst_seen = wit.slips(m_random) ? wit.grow(rules.burst_slip_mild, rules.burst_slip_gross) : 1.0;
		if (m_burst_seen < 1.0)
		{
			wit.note(m_knowledge.account(), "burst", std::format("reads a burst of {} HP in {} ms as {:.0f}% of it", m_burst.window_damage,
				rules.burst_window_ms, m_burst_seen * 100.0));
		}
	}
	m_burst_damage = static_cast<int>(std::lround(burst_damage(m_burst, rules) * m_burst_seen));
	m_burst_round = burst_round_damage(m_burst_damage, rules);
}

bool bot_brain::wants_escape(const bot_session& session, const bot_task& task, bot_time now) const
{
	if (!m_character_known || session.dead() || m_survival.drinking_health()) return false;
	// Not soon after the last escape; an escape now is replaced only once it got away and rested (a cornered one defends instead)
	const auto* escape = dynamic_cast<const survival_task*>(&task);
	const bool is_escape = escape && escape->name() == "escape";
	if (!may_escape_again(is_escape, is_escape && escape->broke_contact(), is_escape ? escape->resting_since() : std::nullopt, m_last_escape_ms, now, m_config.escape))
	{
		return false;
	}
	const bot_character& character = session.character();
	const auto last_drop = session.last_hp_drop_ms();
	const bool attacked = under_attack(session, m_data, now, m_config.escape.attacker_memory_ms)
		|| (!character.poisoned && last_drop && !reached(now, *last_drop + attacked_window_ms));
	if (!attacked) return false;   // the view (a bag scan) only when attacked
	const survival_view view = view_of(session, true);
	const survival_thresholds limits = thresholds();
	// A citizenship request out loses its refusal back-off if dropped: it holds unless the HP is critical
	if (const auto* civil = dynamic_cast<const civil_right_task*>(&task); civil && civil->awaiting_answer() && foreseen_hp(view) >= view.max_hp * limits.flee_hp / 2.0)
	{
		return false;
	}
	// A hunt asked: a monster hitting it that it cannot beat (HH-0703)
	return escape_asked(now) || should_escape(view, limits, true);
}

std::unique_ptr<bot_task> bot_brain::escape_task(task_context& context)
{
	++m_counters.escapes;
	const bot_time now = now_ms();
	m_last_escape_ms = now;
	const survival_view view = view_of(context.session, true);
	const survival_thresholds limits = thresholds();
	survival_view plain = view;
	plain.burst_damage = 0;
	// Only the foreseen burst put it under the line (HH-0702); a run from a player (answer_attack) is neither
	const bool by_burst = should_escape(view, limits, true) && !should_escape(plain, limits, true);
	// A hunt asked (HH-0703): a monster hitting it that it cannot beat, whatever its HP
	const bool by_hitter = escape_asked(now);
	m_escape_asked_until_ms.reset();
	if (by_hitter)
	{
		m_unbeatable = {};   // the run answers this episode: hits after it start a new count
		if (m_escape_route_spot) book_route_flee(*m_escape_route_spot, context.world.spots.spots());
	}
	m_escape_route_spot.reset();
	const std::string burst = view.burst_damage > 0 ? std::format(" less a burst of {} foreseen = {}", view.burst_damage, foreseen_hp(view)) : std::string();
	const std::string reason = by_hitter
		? std::format("{}; HP {}/{}, {} health potions, {} recall scrolls, threat {}", m_escape_asked_why, view.hp, view.max_hp, view.health_items,
			view.recall_items, view.threat)
		: std::format("HP {}/{}{} under {:.0f}%, {} health potions, {} recall scrolls, threat {}", view.hp, view.max_hp, burst, limits.flee_hp * 100.0,
			view.health_items, view.recall_items, view.threat);
	log_decision(context, std::format("escape 1.00 ({})", reason));
	if (by_hitter)
	{
		think(thought_kind::escape, m_knowledge.account(), std::format("runs early from what hits it: {}", reason));
	}
	else if (by_burst)
	{
		think(thought_kind::escape, m_knowledge.account(), std::format("runs early at HP {}/{}: lost {} HP in {} hits within {} ms, threat {}, closing {}; "
			"foresees {} over {:.1f} rounds, leaving {}", view.hp, view.max_hp, m_burst.window_damage, m_burst.window_hits, m_config.escape.burst_window_ms,
			m_burst.threat, m_burst.closing_threat, view.burst_damage, m_config.escape.burst_lookahead_rounds, foreseen_hp(view)));
	}
	// HP for many more rounds of what hits it: perhaps a fight it could have won (HH-0698). Not asked of a burst's early run nor of a run
	// from a hitter it cannot beat, whose own thoughts say why (the question would flood)
	const int rounds = m_config.thoughts.beatable_rounds;
	if (!by_burst && !by_hitter && view.threat > 0 && view.hp >= rounds * view.threat)
	{
		ask(m_knowledge.account(), "escape_beatable", [&]
		{
			return std::format("Fled at HP {}/{} from a threat of {} a round (HP for {} rounds, {} health potions, caution {:.2f}): could it have won "
				"that fight?", view.hp, view.max_hp, view.threat, view.hp / view.threat, view.health_items, m_knowledge.traits().caution);
		});
	}
	return std::make_unique<survival_task>(context, survival_task::mode::escape, reason);
}

void bot_brain::ask_escape(bot_time now, std::string why, std::optional<hunting_spot> route_spot)
{
	m_escape_asked_until_ms = now + m_config.escape.attacker_memory_ms;
	m_escape_asked_why = std::move(why);
	m_escape_route_spot = std::move(route_spot);
}

void bot_brain::book_route_flee(const hunting_spot& spot, const std::vector<hunting_spot>& catalogue)
{
	const double seconds = m_config.travel.unreachable_seconds;
	const std::int64_t now_unix = unix_seconds();
	learn_visit(m_config.travel, m_knowledge.spots(), spot, seconds, 0.0, 0, 0, 0, true, now_unix);
	int booked = 1;
	if (m_config.travel.route_flee_books_map)
	{
		for (const hunting_spot& other : catalogue)
		{
			if (other.map != spot.map || other.key() == spot.key()) continue;
			learn_visit(m_config.travel, m_knowledge.spots(), other, seconds, 0.0, 0, 0, 0, true, now_unix);
			++booked;
		}
	}
	m_shared.flight(spot.key());
	think(thought_kind::spot, m_knowledge.account(), std::format("driven off the way to {}; booked as a fled visit of {:.0f} s with nothing{}",
		spot.key(), seconds, booked > 1 ? std::format(" on all {} spots of {}", booked, spot.map) : std::string()));
	m_knowledge.save(m_knowledge_dir);
}

double bot_brain::grudge_of(std::string_view name) const
{
	const grudge_record* grudge = find_grudge(m_knowledge.grudges(), name);
	return grudge ? grudge_weight(*grudge, m_knowledge.play_seconds(), m_config.pvp.grudge_memory_hours * 3600.0) : 0.0;
}

void bot_brain::add_to_grudge(std::string_view name, double grudge_record::* count)
{
	const double memory = m_config.pvp.grudge_memory_hours * 3600.0;
	grudge_record& grudge = grudge_for(m_knowledge.grudges(), name, m_knowledge.play_seconds(), memory);
	grudge.*count += 1.0;
	grudge.unix_time = unix_seconds();
	forget_old_grudges(m_knowledge.grudges(), m_knowledge.play_seconds(), memory, m_config.pvp.max_grudges);
}

const seen_entity* bot_brain::player_attacker(const task_context& context, bot_time now) const
{
	const bot_session& session = context.session;
	const auto players = session.navigation().view().players();
	const seen_entity* last = nullptr;
	for (const seen_entity* player : players)
	{
		if (!player->name.empty() && hit_me_lately(*player, now, m_config.escape.attacker_memory_ms)
			&& (!last || *player->hit_me_ms > *last->hit_me_ms) && player_swing_counts(session, m_data, *player, now))
		{
			last = player;
		}
	}
	if (last) return last;
	// A spell names no target: an HP fall (not poison) no NPC explains, with a caster in view who may hit it
	const auto drop = session.last_hp_drop_ms();
	if (session.character().poisoned || !drop || reached(now, *drop + attacked_window_ms) || under_attack(session, m_data, now, m_config.escape.attacker_memory_ms))
	{
		return nullptr;
	}
	const map_info* map = m_data.world().find_map(session.navigation().map_name());
	const pvp_fighter self = self_fighter(session);
	for (const seen_entity* player : players)
	{
		if (player->name.empty() || !player->cast_ms || reached(now, *player->cast_ms + attacked_window_ms)) continue;
		if (pvp_verdict_of(fighter_of(*player), self, map, in_own_party(session, *player)) != pvp_verdict::refused) return player;
	}
	return nullptr;
}

void bot_brain::note_player_attacks(const task_context& context, bot_time now)
{
	if (!reached(now, m_next_attack_check_ms)) return;
	m_next_attack_check_ms = now + attack_check_ms;
	const seen_entity* attacker = player_attacker(context, now);
	m_attacker_id = attacker ? std::optional<std::uint16_t>(attacker->id) : std::nullopt;
	if (!attacker) return;
	const auto noted = m_attack_noted.find(attacker->name);
	if (noted != m_attack_noted.end() && !reached(now, noted->second + static_cast<bot_time>(m_config.pvp.attack_memory_seconds) * 1000))
	{
		noted->second = now;   // the same attack goes on
		return;
	}
	m_attack_noted[attacker->name] = now;
	add_to_grudge(attacker->name, &grudge_record::attacks);
	think(thought_kind::pvp, m_knowledge.account(), std::format("pvp: attacked by {} ({}); grudge weight {:.2f}", attacker->name, attacker->side,
		grudge_of(attacker->name)));
}

std::unique_ptr<bot_task> bot_brain::pvp_step(task_context& context, bot_task& task, bool leaving, const invite_board& bots, bot_time now)
{
	if (!m_character_known || context.session.dead()) return nullptr;
	note_player_attacks(context, now);
	if (task.name() == "pvp" || task.name() == "escape") return nullptr;   // fighting or running already
	if (reached(now, m_next_answer_ms) && m_attacker_id)
	{
		// The attacker note_player_attacks found (every attack_check_ms), still in view
		if (const seen_entity* attacker = context.session.navigation().view().find(*m_attacker_id))
		{
			if (auto answer = answer_attack(context, *attacker, now)) return answer;
			m_next_answer_ms = now + answer_retry_ms;
			return nullptr;
		}
	}
	if (leaving) return nullptr;
	return start_fight(context, task, bots, now);
}

std::unique_ptr<bot_task> bot_brain::answer_attack(task_context& context, const seen_entity& attacker, bot_time now)
{
	const pvp_settings& settings = m_config.pvp;
	const personality& traits = m_knowledge.traits();
	const pvp_verdict::type verdict = verdict_now(context, attacker);
	const pvp_reading reading = read_odds(context, attacker, now);
	const double line = pvp_line(settings, settings.answer_odds, traits.aggression, traits.caution);
	const std::string why = std::format("{} ({}) hit it: hitting back is {}, odds {:.2f} against a line of {:.2f} ({})", attacker.name, attacker.side,
		pvp_verdict_name(verdict), reading.odds, line, describe_reading(reading));
	if (answer_of(settings, traits.aggression, verdict, reading.odds, line) == pvp_answer::fight)
	{
		log_decision(context, std::format("pvp answer 1.00 (fights back: {})", why));
		return std::make_unique<pvp_task>(context, attacker, pvp_task::kind::answer, why);
	}
	if (may_escape_again(false, false, std::nullopt, m_last_escape_ms, now, m_config.escape))
	{
		log_decision(context, std::format("pvp answer: runs ({})", why));
		if (reading.odds >= 1.0)
		{
			ask(m_knowledge.account(), "pvp_ran_stronger", [&]
			{
				return std::format("Ran from {} though its odds were {:.2f} (above even, under its line of {:.2f}; aggression {:.2f}, caution {:.2f}): "
					"could it have won?", attacker.name, reading.odds, line, traits.aggression, traits.caution);
			});
		}
		return escape_task(context);
	}
	// Cornered (an escape just ran): it fights back where the rules let it, else it bears it and its task's own answer walks it off
	if (!verdict_accepted(settings, traits.aggression, verdict)) return nullptr;
	log_decision(context, std::format("pvp answer 1.00 (cornered, fights back: {})", why));
	return std::make_unique<pvp_task>(context, attacker, pvp_task::kind::cornered, why);
}

std::unique_ptr<bot_task> bot_brain::start_fight(task_context& context, bot_task& task, const invite_board& bots, bot_time now)
{
	const pvp_settings& settings = m_config.pvp;
	if (!reached(now, m_next_pvp_scan_ms)) return nullptr;
	m_next_pvp_scan_ms = now + settings.scan_ms;
	// A safe point: between fights of a hunt, or on a walk about town; never on an errand, a rest or held by a trade or party ask
	const bool safe_point = (task.name() == "hunt" || task.name() == "wander") && !task.busy_fighting() && !social_hold(now);
	if (!safe_point) return nullptr;
	const personality& traits = m_knowledge.traits();
	// Rested enough for a fight it picks (a hurt bot answers attacks but starts none)
	// No fight it starts while it stands in a hostile unit's zone either (HH-0695): the step aside comes first
	const bool fit = reached(now, m_pvp_after_ms) && !wants_rest(view_of(context.session, false), thresholds())
		&& !in_hazard(m_hazards, context.session.navigation().position());
	// Under start_min_level it starts none; above, its start line rises by its level readiness (d-209: its focus is levelling)
	const double readiness = pvp_level_readiness(settings, context.session.character().level);
	const auto shuns = [&](double grudge) { return grudge > 0.0 && grudge >= settings.grudge_avoid && traits.aggression < 0.5; };

	const seen_entity* best = nullptr;
	pvp_reading best_reading;
	double best_line = 0.0;
	double best_grudge = 0.0;
	const seen_entity* shunned = nullptr;
	// The players weighed and their odds over their line, for the choice thought when it attacks (HH-0698)
	std::vector<const seen_entity*> weighed;
	std::vector<double> margins;
	for (const seen_entity* player : context.session.navigation().view().players())
	{
		if (player->name.empty()) continue;
		const double grudge = grudge_of(player->name);
		const auto cooldown = m_pvp_target_after.find(player->name);
		const bool cooling = cooldown != m_pvp_target_after.end() && !reached(now, cooldown->second);
		const bool by_hazard = in_hazard(m_hazards, player->tile, 1);   // no fight it starts inside a hostile unit's zone (HH-0695)
		if (!fit || by_hazard || readiness <= 0.0 || !may_start_fight(settings, traits.aggression, verdict_now(context, *player), bots.is_bot(player->name), cooling))
		{
			if (shuns(grudge)) shunned = player;
			continue;
		}
		const pvp_reading reading = read_odds(context, *player, now);
		const double line = start_line(settings, traits.aggression, traits.caution, grudge) / readiness;
		weighed.push_back(player);
		margins.push_back(reading.odds / line);
		if (!best || reading.odds / line > best_reading.odds / best_line)
		{
			best = player;
			best_reading = reading;
			best_line = line;
			best_grudge = grudge;
		}
	}
	if (best)
	{
		// One slip roll a scan, on its best candidate: a misjudged target looks easier than it is (HH-0688)
		const wits wit = mind();
		const double odds = misjudged_odds(settings, best_reading.odds, wit, m_random);
		if (odds >= best_line)
		{
			if (odds != best_reading.odds) wit.note(m_knowledge.account(), "pvp odds", std::format("reads {:.2f} as {:.2f} against {}", best_reading.odds, odds, best->name));
			const std::string why = std::format("{} ({}{}), odds {:.2f} against a line of {:.2f} ({}), grudge {:.2f}", best->name, best->side,
				best->pk ? ", a criminal" : "", odds, best_line, describe_reading(best_reading), best_grudge);
			log_decision(context, std::format("pvp 1.00 (attacks {})", why));
			const auto picked = std::find(weighed.begin(), weighed.end(), best);
			think_choice(m_knowledge.account(), "pvp target", margins, static_cast<std::size_t>(picked - weighed.begin()),
				[&weighed](std::size_t i) { return std::format("{} ({})", weighed[i]->name, weighed[i]->side); },
				"scores are odds over its start line", "would the other have been the safer fight");
			return std::make_unique<pvp_task>(context, *best, pvp_task::kind::start, why);
		}
		if (shuns(best_grudge)) shunned = best;
	}
	if (shunned && task.name() == "hunt")
	{
		const auto avoided = m_avoided.find(shunned->name);
		if (avoided != m_avoided.end() && !reached(now, avoided->second)) return nullptr;
		m_avoided[shunned->name] = now + static_cast<bot_time>(settings.target_cooldown_seconds) * 1000;
		think(thought_kind::pvp, m_knowledge.account(), std::format("pvp: leaves its hunt: {} ({}) is here, grudge {:.2f}, and it would not fight "
			"them", shunned->name, shunned->side, grudge_of(shunned->name)));
		task.request_stop();
	}
	return nullptr;
}

void bot_brain::note_pvp_end(std::string_view name, bool won, bot_time now)
{
	const pvp_settings& settings = m_config.pvp;
	m_pvp_after_ms = now + static_cast<bot_time>(settings.fight_cooldown_seconds) * 1000;
	m_pvp_target_after[std::string(name)] = now + static_cast<bot_time>(settings.target_cooldown_seconds) * 1000;
	if (!won || name.empty()) return;
	add_to_grudge(name, &grudge_record::wins);
	m_knowledge.save(m_knowledge_dir);
}

void bot_brain::record_death(const bot_session& session, bot_time now)
{
	const auto& last = session.last_death();
	if (!last) return;
	note(session, now);   // the play time up to the death
	const int config = killer_config(m_data, last->killer);
	auto& deaths = m_knowledge.deaths();
	deaths.push_back({last->map, last->tile.x, last->tile.y, last->killer, last->level, m_knowledge.play_seconds(), config, unix_seconds()});
	m_shared.death(last->map, last->tile.x, last->tile.y, config, last->level);
	m_shared.leg_died(lowercase_map_name(last->map), now);
	forget_old_deaths(deaths, m_knowledge.play_seconds(), death_weighting_for(m_config.travel, 0));
	think(thought_kind::fight, m_knowledge.account(), std::format("died on {} ({},{}) at level {} to {} (npc config {}); {} deaths remembered",
		last->map, last->tile.x, last->tile.y, last->level, last->killer, config, deaths.size()));
	if (last->by_player)
	{
		// A player killed it (HH-0672): a loss in its grudge against them
		add_to_grudge(last->killer, &grudge_record::kills);
		think(thought_kind::pvp, m_knowledge.account(), std::format("pvp: a grudge against {} (weight {:.2f})", last->killer, grudge_of(last->killer)));
	}
	// Dead on the way out of a spot (an escape dropped the visit, then the walk away killed it): the spot pays for it
	if (!m_visit_open && m_last_visit
		&& died_leaving(m_config.travel, m_last_visit->spot, last->map, unix_seconds() - m_last_visit->closed_unix)
		&& charge_death(m_knowledge.spots(), m_last_visit->spot, m_last_visit->counted))
	{
		m_shared.spot_charge(m_last_visit->spot.key(), 1.0, std::max(1.0 - m_last_visit->counted, 0.0));
		think(thought_kind::spot, m_knowledge.account(), std::format("the death is charged to spot {}, left {} s before", m_last_visit->spot.key(),
			unix_seconds() - m_last_visit->closed_unix));
	}
	m_last_visit.reset();
	m_knowledge.save(m_knowledge_dir);
}

std::unique_ptr<bot_task> bot_brain::make_survival(task_context& context, bool leaving)
{
	const survival_view view = view_of(context.session, false);
	const survival_thresholds limits = thresholds();
	m_heal_trip = false;
	if (leaving)
	{
		if (m_logout_rest_done || !hurt_for_logout(view, limits)) return nullptr;
		m_logout_rest_done = true;
		const std::string reason = std::format("HP {}/{}{}, before its logout", view.hp, view.max_hp, view.poisoned ? ", poisoned" : "");
		log_decision(context, std::format("rest 1.00 | logout waits ({})", reason));
		return std::make_unique<survival_task>(context, survival_task::mode::logout_rest, reason);
	}
	if (wants_rest(view, limits))
	{
		// A rest hit its cap (HH-0728): it does not wait to regenerate again at once when a trip to a shop it can pay at is possible
		// (within the door limit, however many tiles to its door); with none it is far from any shop and the rest below is allowed
		const bool paused = !reached(now_ms(), m_rest_pause_until_ms);
		const bool trip_possible = paused && heal_way_now(context.session, context.home_town, now_ms(), true) == heal_way::shop;
		if (pause_blocks_rest(paused, trip_possible))
		{
			m_heal_trip = true;
			log_decision(context, std::format("heal trip 1.00 (HP {}/{} under {:.0f}%, its rest hit {} s, no health potion)", view.hp, view.max_hp,
				limits.rest_below_hp * 100.0, m_config.escape.rest_max_seconds));
			return nullptr;
		}
		if (heal_way_now(context.session, context.home_town, now_ms()) == heal_way::shop)
		{
			// Hurt with no potion and a shop near: it buys one and heals there rather than wait to regenerate (HH-0727)
			m_heal_trip = true;
			log_decision(context, std::format("heal trip 1.00 (HP {}/{} under {:.0f}%, no health potion, shop within {} doors)", view.hp, view.max_hp,
				limits.rest_below_hp * 100.0, m_config.errands.heal_shop_max_doors));
			return nullptr;
		}
		const std::string reason = std::format("HP {}/{} under {:.0f}%", view.hp, view.max_hp, limits.rest_below_hp * 100.0);
		log_decision(context, std::format("rest 1.00 ({})", reason));
		return std::make_unique<survival_task>(context, survival_task::mode::rest, reason);
	}
	// At hunger 0 nothing regenerates: without food the bot can only go on as it is until an errand buys some (HH-0667)
	if (view.hunger == 0 && view.food_items == 0 && view.hp < view.max_hp * limits.rest_below_hp && !m_starving_warned)
	{
		m_starving_warned = true;
		report_candidate(m_knowledge.account(), "starving", std::format("starving (hunger 0, no food) at {}/{} HP: it cannot regenerate until it eats",
			view.hp, view.max_hp), "should it have bought food sooner or left its hunt for town");
	}
	return nullptr;
}

void bot_brain::on_logout(const bot_session& session, bot_time now)
{
	if (!m_character_known) return;   // never reached the game: nothing new to keep
	hb::logger::log<hb::log_channel::brain>("{}: '{}' at logout: {}", m_knowledge.account(), session.character_name(), session.character().summary());
	note(session, now);
	m_shared.vacate();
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
	m_shared.vacate();   // the last task is over: a hunt that never opened a visit (travel failed, replaced) holds no spot; make_hunt occupies again
	if (m_character_known)
	{
		if (auto survival = make_survival(context, leaving)) return survival;
	}
	if (leaving)
	{
		log_decision(context, "logout 1.00 | hunt 0.00 | wander 0.00, leaving");
		return std::make_unique<logout_task>(context);
	}
	std::string civil_note;
	if (m_character_known)
	{
		if (auto civil = make_civil_right(context, civil_note))
		{
			m_last_was_wander = false;
			return civil;
		}
	}
	if (m_character_known)
	{
		if (auto errand = make_errand(context, civil_note))
		{
			m_last_was_wander = false;
			return errand;
		}
	}
	// A player now and then walks about town between hunts, a sociable one more often; never two walks running
	const double wander_score = m_last_was_wander ? 0.0 : 0.05 + 0.15 * m_knowledge.traits().sociability;
	if (m_character_known && !chance(context.random, wander_score))
	{
		if (auto hunt = make_hunt(context, wander_score, civil_note))
		{
			m_last_was_wander = false;
			return hunt;
		}
	}
	m_last_was_wander = true;
	log_decision(context, std::format("wander {:.2f} | hunt {}{}", wander_score, m_character_known ? "not chosen" : "waits for the character",
		civil_note));
	return std::make_unique<wander_task>(context);
}

std::unique_ptr<bot_task> bot_brain::make_civil_right(task_context& context, std::string& note)
{
	const bot_character& character = context.session.character();
	if (m_stays_traveller || !wants_citizenship(character.level, character.location) || cityhall_of(context.home_town).empty()) return nullptr;
	const std::int64_t wait_s = m_knowledge.citizenship().retry_after_unix - unix_seconds();
	if (wait_s > 0)
	{
		note = std::format(" | civil_right waits {} min (refused before)", (wait_s + 59) / 60);
		return nullptr;
	}
	const bot_time now = now_ms();
	if (!reached(now, m_civil_trip_after_ms))
	{
		note = " | civil_right waits (a trip failed)";
		return nullptr;
	}
	if (const auto last_hit = context.session.last_hp_drop_ms(); last_hit && !reached(now, *last_hit + m_config.stats.quiet_after_hit_ms))
	{
		note = " | civil_right waits (hit just now)";
		return nullptr;
	}
	// Near the traveller cap (exp stops at 19) it must go; in its home town or farm it is on the way; elsewhere most go after a hunt
	const map_info* here = m_data.world().find_map(context.session.navigation().map_name());
	const bool near_cap = character.traveller_capped || character.level >= traveller_soon_level;
	const bool home_side = here && here->location == context.home_town;
	const double score = near_cap ? 1.0 : home_side ? 0.9 : 0.6;
	if (!chance(context.random, score))
	{
		note = std::format(" | civil_right {:.2f} not chosen", score);
		return nullptr;
	}
	log_decision(context, std::format("civil_right({}) {:.2f}{}", cityhall_of(context.home_town), score,
		near_cap ? ", near the traveller cap" : home_side ? ", in its home town" : ""));
	return std::make_unique<civil_right_task>(context);
}

errand_call bot_brain::assess_errand(const bot_session& session, std::string_view home_town) const
{
	const errand_settings& settings = m_config.errands;
	const bot_character& character = session.character();
	const personality& traits = m_knowledge.traits();
	const supply_targets targets = errand_targets(settings, m_data, character, m_knowledge.build(), traits.caution, traits.road_stamina_potions, m_hunt_danger);
	const std::vector<int> refused = session.refused_equips();
	const bool caster = is_caster(m_data, character, m_knowledge.build());
	errand_state state = errand_state_of(settings, m_data, character, targets, refused, false, caster);
	state.cannot_carry = character.cannot_carry > m_cannot_carry_seen;
	state.food_run_failed = m_food_run_failed;
	// An upgrade the blacksmith's world.db stock offers within the weapon budget, by the same rule the errand plans with (the real
	// list may lack it: seasons)
	const std::int64_t gold = static_cast<std::int64_t>(character.gold() + bank_gold(character));
	const std::int64_t supplies = supply_estimate(m_data, character, targets,
		{gold, state.free_slots + state.sellable, settings.free_slots_after_buying, settings.supply_keep_gold});
	// A caster fights by spell: its melee weapon is the fallback, never worth a trip; better cast gear is (HH-0668, HH-0687)
	// The spell due is paid first, as the errand plans it (errand_task::plan)
	const std::optional<int> study_id = spell_to_learn(session, home_town);
	const magic_info* spell = study_id ? m_data.magic(*study_id) : nullptr;
	const std::int64_t spell_cost = spell ? spell->gold_cost + m_config.magic.learn_gold_reserve : 0;
	const std::int64_t budget = weapon_budget(settings, gold - spell_cost, supplies, traits.greed);
	const auto stock = world_stock(m_data, errand_keeper::blacksmith);
	state.upgrade = caster ? !cast_gear_offers(m_data, character, stock, budget, current_casting_value(m_data, character, refused, &settings.loot), m_refused_gear).empty()
		: choose_weapon(settings, m_data, character, stock, budget, current_weapon_rate(m_data, character, refused)).has_value();
	return errand_due(settings, state);
}

/// <summary>Whether the bot has a town to run errands in: its side's, else its home town, with shops (aresden or elvine). None while it
/// is a criminal (HH-0695): the town's guards would attack it, so it hunts on until its PK count is gone.</summary>
static bool has_errand_town(std::string_view home_town, const bot_session& session)
{
	if (session.character().pk_count > 0) return false;
	const std::string side = session.character().side();
	return !errand_buildings(side != "none" ? std::string_view(side) : home_town, "gshop").empty();
}

std::unique_ptr<bot_task> bot_brain::make_errand(task_context& context, std::string& note)
{
	if (!has_errand_town(context.home_town, context.session)) return nullptr;
	if (m_heal_trip)
	{
		m_heal_trip = false;
		m_urgent_errand = false;
		return std::make_unique<errand_task>(context, "heal at a shop");
	}
	errand_call call = assess_errand(context.session, context.home_town);
	// A spell it can learn and pay for: a trip to the wizard tower, never urgent (HH-0668)
	if (call.score < m_config.magic.score_learn_spell && spell_to_learn(context.session, context.home_town))
	{
		call = {m_config.magic.score_learn_spell, false, "learn a spell"};
	}
	if (call.score <= 0.0) return nullptr;
	const bot_time now = now_ms();
	if (!errand_may_start(m_config.errands, call, now, m_last_errand_ms, m_errand_failed_ms, m_short_errands))
	{
		note += std::format(" | errand {:.2f} waits ({})", call.score, call.reason);
		return nullptr;
	}
	log_decision(context, std::format("errand {:.2f} ({}{}){}", call.score, call.reason, call.urgent ? ", urgent" : "", note));
	m_urgent_errand = false;
	return std::make_unique<errand_task>(context, std::string(call.reason));
}

bool bot_brain::note_idle(const bot_session& session, std::string_view kind, bot_time since, bot_time now)
{
	if (!idle_long_enough(since, now, m_config.idle.log_seconds)) return false;
	const int seconds = static_cast<int>((now - since) / 1000);
	++m_counters.idles;
	m_counters.idle_seconds += seconds;
	const navigator& nav = session.navigation();
	hb::logger::log<hb::log_channel::brain>("{}: idle {} {} s at {} ({},{})", session.account(), kind, seconds, nav.map_name(), nav.position().x,
		nav.position().y);
	return true;
}

heal_way bot_brain::heal_way_now(const bot_session& session, std::string_view home_town, bot_time now, bool any_distance) const
{
	const survival_view view = view_of(session, false);
	const survival_thresholds limits = thresholds();
	if (view.health_items > 0) return heal_way_for(view, limits, std::nullopt, 0, false);
	const bot_character& character = session.character();
	std::optional<int> doors;
	bool can_buy = false;
	if (m_character_known && has_errand_town(home_town, session))
	{
		const std::string side = character.side();
		const auto shops = errand_buildings(side != "none" ? std::string_view(side) : home_town, "gshop");
		const std::string_view map = session.navigation().map_name();
		std::string first_hop;   // the map the first door of the nearest route leads to
		for (const std::string& shop : shops)
		{
			if (map == shop)
			{
				doors = 0;
				break;
			}
			if (const auto route = find_map_route(m_data.world(), m_config.travel, map, shop, std::max(character.level, 1)))
			{
				const int count = static_cast<int>(route->size());
				if (!doors || count < *doors)
				{
					doors = count;
					first_hop = route->front();
				}
			}
		}
		// A first door farther than escape.rest_shop_tiles is no shop near (HH-0728, d-193: out in the middle of nowhere it may rest)
		if (!any_distance && doors && *doors > 0
			&& !shop_door_within(m_data.world().door_tiles(map, first_hop), session.navigation().position(), m_config.escape.rest_shop_tiles))
		{
			doors.reset();
		}
		const int price = cheapest_price(m_data, character, item_use::health);
		const bool backed_off = m_errand_failed_ms && !reached(now, *m_errand_failed_ms + static_cast<bot_time>(m_config.errands.failure_backoff_minutes) * 60000);
		can_buy = price > 0 && static_cast<std::int64_t>(character.gold() + bank_gold(character)) >= price && !backed_off;
	}
	return heal_way_for(view, limits, doors, m_config.errands.heal_shop_max_doors, can_buy);
}

bool bot_brain::errand_urgent(const bot_session& session, std::string_view home_town, bot_time now)
{
	if (!m_character_known || !has_errand_town(home_town, session)) return false;
	if (!reached(now, m_next_urgent_check_ms)) return m_urgent_errand;
	m_next_urgent_check_ms = now + static_cast<bot_time>(m_config.errands.urgent_check_seconds) * 1000;
	const errand_call call = assess_errand(session, home_town);
	m_urgent_errand = call.urgent && errand_may_start(m_config.errands, call, now, m_last_errand_ms, m_errand_failed_ms, m_short_errands);
	return m_urgent_errand;
}

void bot_brain::note_errand(bool ok, const errand_totals& totals, const bot_session& session, bot_time now)
{
	m_last_errand_ms = now;
	// An errand that ends with no health potion (bag full, too heavy, no stock, gold spent elsewhere) backs off, so the urgent restock and
	// the heal trip are not started again at once (HH-0737)
	if (errand_left_without_potions(m_data, session.character())) m_errand_failed_ms = now;
	// Still out of supplies (a forgetful slip, too little gold or room): the next supply errand soon only up to supplies_short_limit (HH-0769)
	const errand_settings& settings = m_config.errands;
	const personality& traits = m_knowledge.traits();
	const supply_targets targets = errand_targets(settings, m_data, session.character(), m_knowledge.build(), traits.caution, traits.road_stamina_potions,
		m_hunt_danger);
	const bool short_of_supplies = errand_state_of(settings, m_data, session.character(), targets, session.refused_equips(), false,
		is_caster(m_data, session.character(), m_knowledge.build())).out_of_supplies;
	m_short_errands = short_of_supplies ? m_short_errands + 1 : 0;
	m_cannot_carry_seen = session.character().cannot_carry;
	if (ok) ++m_counters.errands;
	else
	{
		++m_counters.errands_failed;
		m_errand_failed_ms = now;
	}
	m_counters.sold_gold += totals.sold_gold;
	m_counters.spent_gold += totals.spent_gold;
	m_counters.banked_gold += totals.banked_gold;
	errand_record& record = m_knowledge.errands();
	if (ok) ++record.errands;
	record.sold_gold += totals.sold_gold;
	record.spent_gold += totals.spent_gold;
	record.banked_gold += totals.banked_gold;
	record.last_unix = unix_seconds();
	m_urgent_errand = false;
	m_next_urgent_check_ms = now + static_cast<bot_time>(m_config.errands.urgent_check_seconds) * 1000;
	// Starving still with nothing bought (none sold, no slot or gold): another trip would not help, so it waits the normal spacing
	const bot_character& character = session.character();
	m_food_run_failed = totals.food_bought == 0 && character.hunger >= 0 && character.hunger <= m_config.errands.starving_hunger
		&& count_for(m_data, character, item_use::food) == 0;
	m_knowledge.save(m_knowledge_dir);
}

/// <summary>The town a bot lives from: its side's town, else its home town.</summary>
static std::string town_of(const bot_character& character, std::string_view home_town)
{
	const std::string side = character.side();
	return side != "none" ? side : std::string(home_town);
}

bool bot_brain::can_recall(const bot_session& session) const
{
	// A scroll only: the hunt's leaving recall reads one (recall_before_ending); the spell stays the escape task's
	return count_for(m_data, session.character(), item_use::recall) > 0;
}

std::optional<escape_door> bot_brain::refuge_door(const task_context& context, escape_door_ask ask) const
{
	const bot_character& character = context.session.character();
	travel_input me;
	const weapon_arm arm = weapon_of(m_data, character);
	me.me.level = std::max(character.level, 1);
	me.me.hp = me.me.max_hp = std::max(character.max_hp, 1);
	me.me.damage_per_swing = arm.damage;
	me.me.swing_ms = arm.swing_ms;
	me.me.caution = m_knowledge.traits().caution;
	apply_prey_gate(me.me, m_config.travel);
	me.deaths = &m_knowledge.deaths();
	me.play_seconds = m_knowledge.play_seconds();
	me.monster = [this](int config_id) { return m_knowledge.monster(config_id); };
	ask.too_dangerous = [&](std::string_view dest) { return map_too_dangerous(m_config.travel, m_data, dest, me); };
	return escape_door_from(context.world.world, m_config.travel, context.world.maps.get(ask.map), ask);
}

void bot_brain::note_spot_visit(const hunting_spot& spot, double seconds, double exp, int kills, int deaths, int potions, bool went_well,
	double bad_end)
{
	learn_visit(m_config.travel, m_knowledge.spots(), spot, seconds, exp, kills, deaths, potions, bad_end, unix_seconds());
	m_shared.visit(spot.key(), {seconds, exp, static_cast<double>(kills), static_cast<double>(deaths), bad_end});
	m_visit_open = false;
	if (deaths > 0) m_last_visit.reset();   // its death is counted
	else m_last_visit = closed_visit{spot, unix_seconds(), bad_end};
	const spot_stats* learned = learned_at(m_knowledge.spots(), spot);
	const std::string key = spot.key();
	m_last_good_spot = went_well ? key : std::string();
	const double hours = learned ? learned->seconds / 3600.0 : 0.0;
	const double measured = learned && learned->seconds > 0.0 ? learned->exp / learned->seconds * 3600.0 : 0.0;
	const int visits = learned ? learned->visits : 0;
	if (m_spot.key == key)
	{
		m_spot.learned_hours = hours;
		m_spot.learned_exp_per_hour = measured;
		m_spot.visits = visits;
	}
	think(thought_kind::spot, m_knowledge.account(), std::format("spot {} visit: {:.1f} min, {:.0f} exp ({:.0f}/h), {} kills, {} deaths, {} potions{}; "
		"measured there {:.0f}/h over {:.2f} h in {} visits, {:.1f} bad ends", key, seconds / 60.0, exp, seconds > 0.0 ? exp / seconds * 3600.0 : 0.0,
		kills, deaths, potions, bad_end > 0.0 ? std::format(", ended badly ({:.1f})", bad_end) : std::string(), measured, hours, visits, learned ? learned->bad_ends : 0.0));
	m_knowledge.save(m_knowledge_dir);
}

void bot_brain::note_box_in(std::string_view map, tile_pos tile)
{
	// Ringed in a defence by the spot it just left (HH-0697: three errand defences at elvbrk22 after a visit closed well): that spot pays
	// one bad end, once; only within bad_end_seconds of the close and spot_reach_tiles of the spot, as a death on the way out
	if (m_visit_open || !m_last_visit) return;
	const double amount = m_config.travel.bad_end_flight_share - m_last_visit->counted;
	if (amount <= 0.0) return;
	const hunting_spot& spot = m_last_visit->spot;
	if (!died_leaving(m_config.travel, spot, map, unix_seconds() - m_last_visit->closed_unix)
		|| tiles_from_spot(spot, tile) > m_config.travel.spot_reach_tiles)
	{
		return;
	}
	if (!charge_bad_end(m_knowledge.spots(), spot, amount)) return;
	m_last_visit->counted += amount;
	m_shared.spot_charge(m_last_visit->spot.key(), 0.0, amount);
	m_shared.box_in(std::string(map), tile.x, tile.y, m_last_visit->spot.key());
	if (m_last_good_spot == m_last_visit->spot.key()) m_last_good_spot.clear();
	think(thought_kind::spot, m_knowledge.account(), std::format("a ring closed round it on {}: spot {} counts a bad end", map,
		m_last_visit->spot.key()));
	m_knowledge.save(m_knowledge_dir);
}

void bot_brain::share_box_in(std::string_view map, tile_pos tile, const std::string& spot_key)
{
	m_shared.box_in(std::string(map), tile.x, tile.y, spot_key);
}

void bot_brain::note_william(bool ok, std::string_view dest, std::string_view why)
{
	if (ok) return;
	m_william_after_ms = now_ms() + static_cast<bot_time>(m_config.travel.william_backoff_minutes) * 60000;
	report_candidate(m_knowledge.account(), "william", std::format("William trip to {} failed ({}); no other for {} min", dest, why,
		m_config.travel.william_backoff_minutes), "is the teleport list or its gold rule not what the bot expects");
}

std::unique_ptr<bot_task> bot_brain::make_hunt(task_context& context, double wander_score, std::string_view note)
{
	const bot_character& character = context.session.character();
	const navigator& nav = context.session.navigation();
	const int level = std::max(character.level, 1);
	const travel_settings& travel = m_config.travel;
	const personality& traits = m_knowledge.traits();

	travel_input input;
	const weapon_arm arm = weapon_of(m_data, character);
	input.me.level = level;
	input.me.hp = std::max(character.max_hp, 1);
	input.me.max_hp = std::max(character.max_hp, 1);
	input.me.damage_per_swing = arm.damage;
	input.me.swing_ms = arm.swing_ms;
	input.me.caution = traits.caution;
	apply_prey_gate(input.me, travel);
	input.location = character.location;
	input.home_town = town_of(character, context.home_town);
	input.current_map = nav.map_name();
	input.position = nav.position();
	input.maps = &context.world.maps;
	input.curiosity = traits.curiosity;
	input.health_potions = count_for(m_data, character, item_use::health);
	input.can_recall = can_recall(context.session);
	input.food = count_for(m_data, character, item_use::food);
	input.hunger = character.hunger;
	input.logout_timeout_seconds = m_config.logout.task_timeout_seconds;
	input.learned = &m_knowledge.spots();
	input.deaths = &m_knowledge.deaths();
	input.play_seconds = m_knowledge.play_seconds();
	input.last_spot = m_last_good_spot;
	input.crowd_players = [this, now = now_ms()](const hunting_spot& spot) { return expected_players(spot, now); };
	input.crowd_tolerance = crowd_tolerance(traits.sociability);
	input.spot_cooling = [this, now = now_ms()](const hunting_spot& spot) { return m_crowd_cool_offs.cooling(spot.key(), now); };
	input.map_cooling = [this, now = now_ms()](std::string_view map) { return m_exit_cool_offs.cooling(map, now); };
	input.monster = [this](int config_id) { return m_knowledge.monster(config_id); };

	// A caster is judged by its spells against each kind at its full MP, not by its weapon (HH-0687)
	input.by_spell = caster_fit(m_config.magic, m_data, character, input.me,
		landed_cast_cycle_ms(m_config.magic, cast_cycle_ms(m_config.magic, nav.cast_frames_ms()), cast_interrupt_share()), nav.cast_frames_ms(),
		input.health_potions, is_caster(m_data, character, m_knowledge.build()));
	if (input.by_spell) input.pits = pit_spot_rules_of(m_config.magic, nav.cast_frames_ms());

	// The whole world's spots (HH-0669), ranked
	const std::vector<hunting_spot>& spots = context.world.spots.spots();
	const wits wit = mind();
	bool slipped = false;
	// What its faction's pool says of each spot (HH-0707): one slip draw a choice makes the four shared mistakes, none at intelligence 1
	shared_reader reader = m_shared.reader(traits.curiosity, traits.caution);
	if (reader.pool)
	{
		reader.mistakes = draw_shared_mistakes(wit, context.random, m_config.shared.wrong_band_max_shift);
		for (const std::string& text : shared_mistake_texts(reader.mistakes)) wit.note(m_knowledge.account(), "shared", text);
		input.shared = &reader;
	}
	std::vector<spot_rank> ranks = rank_spots(travel, m_data, spots, input);
	auto choice = pick_spot(ranks, traits.curiosity, context.random, travel.spot_tie_share);
	const auto eligible = std::count_if(ranks.begin(), ranks.end(), [](const spot_rank& rank) { return rank.eligible; });
	if (choice && wit.slips(context.random))
	{
		// A slip takes a worse spot (HH-0688), ranked with its danger-share limit moved its mistake size of the way to 1: a bright bot takes
		// the next-best open spot, a new player any open one, perhaps where many monsters are too strong for it. The level, depth, recall,
		// side and kill-fast rules stay absolute, and a spot it remembers dying near (death factor under 1) is never a slip's choice. A caster
		// ranked by its weapon (no spot open by its spells) stays ranked by it
		travel_input bolder = input;
		bolder.danger_slack = wit.size();
		if (!ranks.empty() && ranks.front().by_weapon) bolder.by_spell = {};
		std::vector<spot_rank> wider = rank_spots(travel, m_data, spots, bolder);
		std::vector<double> scores;
		scores.reserve(wider.size());
		for (const spot_rank& rank : wider) scores.push_back(rank.eligible && rank.spot_death_factor >= 1.0 ? rank.score : -1.0);
		if (const auto other = wit.worse_pick(scores, *choice, context.random))
		{
			wit.note(m_knowledge.account(), "spot", std::format("hunts {} (score {:.0f}, danger {:.0f}%) instead of {} ({:.0f})",
				spots[wider[*other].index].key(), wider[*other].score, wider[*other].danger_share * 100.0, spots[ranks[*choice].index].key(),
				ranks[*choice].score));
			ranks = std::move(wider);
			choice = other;
			slipped = true;
		}
	}
	if (!choice)
	{
		// Once per no_spot_warning_ms at warn (it holds until the bot levels or moves); the repeats on debug
		const bot_time now = now_ms();
		const auto fact = std::format("no reachable hunting spot from {} at level {} ({} spots known)", nav.map_name(), level, spots.size());
		if (reached(now, m_next_no_spot_warning_ms))
		{
			m_next_no_spot_warning_ms = now + no_spot_warning_ms;
			report_candidate(m_knowledge.account(), "no_spot", fact, "does a level band, avoid_maps or the depth rules leave it nowhere to hunt");
		}
		else
		{
			hb::logger::debug<hb::log_channel::brain>("{}: report candidate: {}", m_knowledge.account(), fact);
		}
		return nullptr;
	}
	const spot_rank& rank = ranks[*choice];
	const hunting_spot& spot = spots[rank.index];
	m_shared.occupy(spot.key());
	if (thoughts().enabled())
	{
		// The ranking as a choice (HH-0698); the plan line below carries the why. A close pair is settled by the tie rule (the nearer, the
		// emptier, the random one), so it asks nothing
		std::vector<double> scores;
		scores.reserve(ranks.size());
		for (const spot_rank& option : ranks) scores.push_back(option.eligible ? option.score : -1.0);
		std::string pool_note;
		if (reader.pool && std::abs(rank.shared_effect - 1.0) > m_config.shared.note_share)
		{
			pool_note = std::format("shared: spot {} {:.0f} exp/h from {} bots, {:.2f} h of theirs (trust {:.2f}), effect x{:.2f}", spot.key(),
				rank.pooled.exp_rate, rank.pooled.reporters, rank.pooled.seconds / 3600.0, rank.pooled.trust, rank.shared_effect);
		}
		think_choice(m_knowledge.account(), "spot", scores, *choice, [&](std::size_t i)
		{
			return std::format("{} ({:.0f} exp/h)", spots[ranks[i].index].key(), ranks[i].estimate);
		}, pool_note, "");
		// Said only when the pool's danger alone moved the choice off a spot (never after a slip)
		if (const auto avoided = slipped ? std::nullopt : spot_avoided_by_pool(ranks, *choice))
		{
			const spot_rank& off = ranks[*avoided];
			think(thought_kind::spot, m_knowledge.account(), std::format("shared: avoids {}: {:.1f} deaths, {:.1f} hazards reported by others (x{:.2f})",
				spots[off.index].key(), off.pooled.deaths, off.pooled.hazards, off.pooled.danger));
		}
	}
	const spot_stats* learned = learned_at(m_knowledge.spots(), spot);
	m_spot = {spot.key(), rank.estimate, learned && learned->seconds > 0.0 ? learned->exp / learned->seconds * 3600.0 : 0.0, rank.learned_hours,
		rank.visits};
	m_hunt_danger = hunt_recall_danger(m_config.errands, m_data, spot, rank.danger_share, rank.death_factor, rank.pooled.danger);
	const npc_info* npc = m_data.npc(spot.npc_config_id);
	const auto own_kinds = std::count_if(spot.mix.begin(), spot.mix.end(), [](const mix_entry& entry) { return !entry.roaming; });
	const std::string what = spot.random_cell ? std::format("mix of {} kinds, mostly {}", own_kinds, npc ? npc->name : "?")
		: std::format("{} x{}", npc ? npc->name : "?", spot.max_mobs);
	const std::string why = std::format("exp/h {:.0f} (prior {:.0f}, measured {:.2f} h in {} visits), danger {:.0f}%, deaths x{:.2f}, bad ends {:.1f}, "
		"curiosity +{:.2f}, route {}, depth {}; {} of {} spots open", rank.estimate, rank.prior, rank.learned_hours, rank.visits,
		rank.danger_share * 100.0, rank.death_factor, rank.bad_ends, rank.explore, rank.route_cost, rank.depth, eligible, spots.size());
	// HH-0772: which rules closed the spots and what the best others scored, part by part (built only when travel.log_plan_ranking is on)
	if (travel.log_plan_ranking)
	{
		hb::logger::debug<hb::log_channel::brain>("{} plan ranking (level {}, on {}): {}", m_knowledge.account(), level, nav.map_name(),
			rank_breakdown(travel, spots, ranks, *choice, 3));
	}

	// William's teleport when it saves the walk (HH-0669)
	if (spot.map != nav.map_name() && reached(now_ms(), m_william_after_ms))
	{
		auto trip = william_route(travel, m_data, character.location, level, character.gold(), nav.map_name(), spot.map,
			m_shared.pool());
		// A landing on the spot's map where no walk or door of the map leads to the spot (dglv2's regions, HH-0759) is no trip: the doors
		// were ranked
		if (trip && !william_lands_in_reach(*trip, spot, m_data.world(), context.world.maps)) trip.reset();
		// A slip forgets the city hall's teleport and walks the long way (HH-0688)
		if (trip && wit.slips(context.random))
		{
			wit.note(m_knowledge.account(), "travel", std::format("walks to {} instead of William's teleport to {} (saves {})", spot.map, trip->dest_map,
				trip->saving));
		}
		else if (trip)
		{
			log_decision(context, std::format("travel(william {} -> {}, {} gold, saves {}) for hunt({} {}) {:.0f} | wander {:.2f}{} ({})", trip->hall,
				trip->dest_map, trip->cost, trip->saving, spot.key(), what, rank.score, wander_score, note, why));
			return std::make_unique<william_task>(context, trip->teleport_id, trip->hall, trip->dest_map, trip->cost);
		}
	}

	// A hunt lasts 10 to 40 minutes, longer for a bot that likes long sessions
	const double length_scale = std::clamp(traits.session_minutes / 90.0, 0.5, 2.0);
	const int minutes = static_cast<int>(random_between(context.random, 10, 40) * length_scale);
	log_decision(context, std::format("hunt({} {}) {:.0f} | wander {:.2f}{} ({}, {} min)", spot.key(), what, rank.score, wander_score, note, why,
		minutes));
	return std::make_unique<hunt_task>(context, spot, static_cast<bot_time>(std::max(minutes, 5)) * 60000, rank.depth, rank.gate_dropped);
}

void bot_brain::note_kill(int config_id, int swings, int damage_taken, int hits_taken, bool by_spell)
{
	++m_counters.kills;
	m_knowledge.learn_kill(config_id, swings, hits_taken > 0 ? static_cast<double>(damage_taken) / hits_taken : 0.0, hits_taken > 0, by_spell);
}

bool bot_brain::casting(const bot_session& session, bot_time now)
{
	const bot_character& character = session.character();
	if (!m_character_known || !reached(now, m_cast_backoff_until_ms) || !is_caster(m_data, character, m_knowledge.build())) return false;
	const magic_settings& magic = m_config.magic;
	// A mana potion keeps it casting only where survival_guard drinks one; above that it would wait for MP it never gets
	const bool drinks = character.max_mp > 0 && character.mp < character.max_mp * thresholds().mana;
	const int potions = drinks ? count_for(m_data, character, item_use::mana) : 0;
	const bool now_casting = casting_mode(magic, m_casting, character.mp, character.max_mp, cheapest_attack_mana(magic, m_data, character), potions);
	if (now_casting != m_casting)
	{
		hb::logger::log<hb::log_channel::brain>("{}: {} at {}/{} MP", m_knowledge.account(), now_casting ? "casts again" : "fights with its weapon",
			character.mp, character.max_mp);
		m_casting = now_casting;
		// A slip (HH-0688): the melee weapon stays in hand a while though the MP came back; one roll a change of mode, and only when its
		// fallback is a melee weapon (a wand in hand casts and fights alike: nothing to keep)
		const wits wit = mind();
		const bool melee_fallback = now_casting
			&& caster_hands(m_data, character, hands_mode::melee, session.refused_equips(), &m_config.errands.loot).kind == hands_kind::melee;
		if (const bot_time linger = melee_fallback ? melee_linger(magic, wit, m_random) : 0; linger > 0)
		{
			m_melee_linger_until_ms = now + linger;
			wit.note(m_knowledge.account(), "melee_linger", std::format("keeps fighting with its weapon {:.1f} s more at {}/{} MP",
				linger / 1000.0, character.mp, character.max_mp));
		}
	}
	return m_casting && reached(now, m_melee_linger_until_ms);
}

bool bot_brain::out_of_mana(const bot_session& session, bot_time now)
{
	casting(session, now);   // settles the mode
	return m_character_known && reached(now, m_cast_backoff_until_ms) && !m_casting && is_caster(m_data, session.character(), m_knowledge.build());
}

void bot_brain::update_loadout(bot_session& session, bool fighting, bot_time now)
{
	if (!m_character_known || session.dead() || !reached(now, m_next_loadout_ms)) return;
	const magic_settings& magic = m_config.magic;
	m_next_loadout_ms = now + magic.loadout_check_ms;
	const bot_character& character = session.character();
	if (!is_caster(m_data, character, m_knowledge.build())) return;
	// Cast gear the server refused to equip is never bought again (cast_gear_offers), whatever slot it was in
	for (const int slot : session.refused_equips())
	{
		const int id = character.bag[static_cast<std::size_t>(slot)].item_id;
		const item_info* info = m_data.item(id);
		if (info && allows_casting(*info) && std::find(m_refused_gear.begin(), m_refused_gear.end(), id) == m_refused_gear.end())
		{
			m_refused_gear.push_back(id);
			hb::logger::log<hb::log_channel::brain>("{}: hands: the server refused {}; never bought again", m_knowledge.account(), info->name);
		}
	}
	if (m_hands_release_slot >= 0)
	{
		// A release out: its ItemReleased unmarks the slot; none within hands_answer_ms means it was not worn there (as free_hands)
		const auto slot = static_cast<std::size_t>(m_hands_release_slot);
		if (slot < character.bag.size() && character.bag[slot].equipped)
		{
			if (!reached(now, m_hands_release_ms + magic.hands_answer_ms)) return;
			session.drop_equip_mark(m_hands_release_slot);
		}
		m_hands_release_slot = -1;
	}
	// A melee weapon only in a fight it does not cast in, put away only once it casts again; else its wand or empty hands
	const hands_mode mode = casting(session, now) ? hands_mode::casting : fighting ? hands_mode::melee : hands_mode::waiting;
	const hands_step step = caster_hands(m_data, character, mode, session.refused_equips(), &m_config.errands.loot);
	if (step.equip >= 0)
	{
		const item_info* info = m_data.item(character.bag[static_cast<std::size_t>(step.equip)].item_id);
		if (session.equip_item(step.equip))
		{
			hb::logger::log<hb::log_channel::brain>("{}: hands: takes out {} ({}) at {}/{} MP", m_knowledge.account(), info ? info->name : "?",
				step.kind == hands_kind::melee ? "a melee weapon: out of mana in a fight" : "cast gear", character.mp, character.max_mp);
		}
		return;
	}
	if (step.release < 0 || fighting) return;   // in a fight the cast frees the hands (spell_caster::free_hands)
	const item_info* info = m_data.item(character.bag[static_cast<std::size_t>(step.release)].item_id);
	if (session.release_item(step.release))
	{
		m_hands_release_slot = step.release;
		m_hands_release_ms = now;
		hb::logger::log<hb::log_channel::brain>("{}: hands: puts away {} to cast ({})", m_knowledge.account(), info ? info->name : "?",
			step.kind == hands_kind::cast_gear ? "with its wand" : "bare-handed");
	}
}

double bot_brain::cast_interrupt_share() const
{
	const int interrupted = static_cast<int>(std::count(m_recent_casts.begin(), m_recent_casts.end(), true));
	return interrupt_share(m_config.magic, interrupted, static_cast<int>(m_recent_casts.size()));
}

void bot_brain::note_cast(cast_outcome outcome, bot_time now)
{
	if (outcome == cast_outcome::landed || outcome == cast_outcome::fizzled || outcome == cast_outcome::interrupted)
	{
		m_recent_casts.push_back(outcome == cast_outcome::interrupted);
		while (static_cast<int>(m_recent_casts.size()) > m_config.magic.interrupt_window_casts) m_recent_casts.pop_front();
	}
	switch (outcome)
	{
	case cast_outcome::landed:      ++m_counters.casts_landed; m_unpaid_in_row = 0; break;
	case cast_outcome::fizzled:     ++m_counters.casts_fizzled; m_unpaid_in_row = 0; break;   // the server answered: not a lost release
	case cast_outcome::unpaid:      ++m_counters.casts_unpaid; ++m_unpaid_in_row; break;
	case cast_outcome::interrupted: ++m_counters.casts_interrupted; break;
	case cast_outcome::refused:     ++m_counters.casts_refused; break;
	case cast_outcome::none:
	case cast_outcome::released:
	case cast_outcome::abandoned:   break;
	}
	if (m_unpaid_in_row < m_config.magic.max_failed_casts) return;
	m_unpaid_in_row = 0;
	m_cast_backoff_until_ms = now + static_cast<bot_time>(m_config.magic.cast_backoff_seconds) * 1000;
	report_candidate(m_knowledge.account(), "casts_unpaid", std::format("{} releases in a row went unanswered (no MP, no fizzle: refused); fights "
		"with its weapon for {} s", m_config.magic.max_failed_casts, m_config.magic.cast_backoff_seconds),
		"is the server refusing these casts for a rule the bot does not know");
}

std::optional<int> bot_brain::spell_to_learn(const bot_session& session, std::string_view home_town) const
{
	const bot_time backoff_ms = static_cast<bot_time>(m_config.magic.study_backoff_minutes) * 60000;
	if (m_study_refused_ms && !reached(now_ms(), *m_study_refused_ms + backoff_ms)) return std::nullopt;
	const bot_character& character = session.character();
	const std::string side = character.side();
	if (tower_of(side != "none" ? std::string_view(side) : home_town).empty()) return std::nullopt;
	const std::optional<int> id = next_spell_to_learn(m_config.magic, m_data, character, m_knowledge.build());
	const magic_info* spell = id ? m_data.magic(*id) : nullptr;
	if (!spell) return std::nullopt;
	// What the errand would buy first comes off the gold, as the tower stop reckons it (errand_task::act_tower)
	const errand_settings& settings = m_config.errands;
	const std::int64_t gold = static_cast<std::int64_t>(character.gold() + bank_gold(character));
	const supply_targets targets = errand_targets(settings, m_data, character, m_knowledge.build(), m_knowledge.traits().caution,
		m_knowledge.traits().road_stamina_potions, m_hunt_danger);
	const int free_slots = static_cast<int>(character.bag.size()) - character.bag_used();
	const std::int64_t supplies = supply_estimate(m_data, character, targets, {gold, free_slots, settings.free_slots_after_buying, settings.supply_keep_gold});
	if (!can_afford_spell(m_config.magic, *spell, gold - supply_reserve(settings, supplies))) return std::nullopt;
	return id;
}

void bot_brain::note_spell_study(bool learned, int magic_id, bot_time now)
{
	const magic_info* spell = m_data.magic(magic_id);
	const std::string name = spell ? spell->name : std::format("spell {}", magic_id);
	if (learned)
	{
		++m_counters.spells_learned;
		hb::logger::log<hb::log_channel::brain>("{}: learned {} at the wizard tower", m_knowledge.account(), name);
		return;
	}
	m_study_refused_ms = now;
	report_candidate(m_knowledge.account(), "tower", std::format("the wizard tower refused {} (or did not answer); no other spell for {} min", name,
		m_config.magic.study_backoff_minutes), "is a requirement of this spell (INT, gold, the list) missing from the bot's rule");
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
	thought_stream& stream = thoughts();
	const bool to_log = m_config.brain.decision_log && (!stream.enabled() || stream.settings().to_log);
	if (!to_log && !stream.enabled()) return;
	const bot_character& character = context.session.character();
	const std::string text = std::format("{} (level {}, {}, {}, gold {})", scores, character.level, build_name(m_knowledge.build()),
		context.session.navigation().map_name(), character.gold());
	keep_thought(thought_kind::plan, m_knowledge.account(), text);
	if (to_log) hb::logger::log<hb::log_channel::brain>("{} plan: {}", m_knowledge.account(), text);
}

} // namespace hb::bot_host
