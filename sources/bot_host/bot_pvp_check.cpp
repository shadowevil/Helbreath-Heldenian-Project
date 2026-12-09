// bot_pvp_check.cpp: HH-0672's --brain-check part: the 2.20 PvP rules table, odds and lines, answers, the switches, grudges and their
// brain file round trip, a player's swing at the bot on the wire, the slip at intelligence 1, and the pvp keys of bots.json.

#include "bot_brain_check.h"
#include "bot_game_data.h"
#include "bot_knowledge.h"
#include "bot_pvp.h"
#include "bot_wire.h"
#include "bot_world_view.h"
#include "net_messages.h"
#include "packet/shared_packets.h"
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <system_error>
#include <vector>

namespace hb::bot_host
{

/// <summary>A synthetic map row for the rules table.</summary>
static map_info pvp_map(std::string_view location, bool attack = true, bool fight_zone = false, int type = 0)
{
	map_info map;
	map.location = std::string(location);
	map.attack_enabled = attack;
	map.fight_zone = fight_zone;
	map.map_type = type;
	return map;
}

static void check_pvp_rules(check_list& checks)
{
	using v = pvp_verdict::type;
	const pvp_fighter ares{"aresden", false, false, false, {100, 100}};
	const pvp_fighter elv{"elvine", false, false, false, {101, 100}};
	const pvp_fighter ares_mate{"aresden", false, false, false, {101, 100}};
	const pvp_fighter traveller{"none", false, false, false, {101, 100}};
	pvp_fighter criminal_mate = ares_mate;
	criminal_mate.pk = true;
	pvp_fighter civilian = elv;
	civilian.hunter = true;
	pvp_fighter civilian_pk = civilian;
	civilian_pk.pk = true;
	pvp_fighter gm = elv;
	gm.untouchable = true;
	const map_info middle = pvp_map("middleland");
	const map_info aresden = pvp_map("aresden");
	const map_info elvine = pvp_map("elvine");
	const map_info shop = pvp_map("aresden", false);
	const map_info arena = pvp_map("fightzone1", true, true);
	const map_info bisle = pvp_map("bisle", true, false, 1);
	map_info rect = middle;
	rect.no_attack.push_back({95, 95, 5, 5});    // covers 95..100 both ways (x + w inclusive, map.cpp)
	map_info jail = middle;
	jail.no_attack.push_back({-10, -10, 0, 0});

	const auto expect = [&checks](v got, v want, std::string_view what)
	{
		checks.expect(got == want, std::format("pvp rules: {}", what), std::format("{} (want {})", pvp_verdict_name(got), pvp_verdict_name(want)));
	};
	expect(pvp_verdict_of(ares, elv, &middle, false), v::lawful, "an enemy citizen on a plain map is lawful (_bGetIsPlayerHostile)");
	expect(pvp_verdict_of(ares, elv, &aresden, false), v::lawful, "an enemy in the attacker's town is lawful (town protection is same side only)");
	expect(pvp_verdict_of(ares, elv, nullptr, false), v::refused, "a map it does not know is refused");
	expect(pvp_verdict_of(ares, elv, &shop, false), v::refused, "attack_enabled 0 (shops, halls, warehouses) refuses");
	expect(pvp_verdict_of(ares, elv, &rect, false), v::refused, "the attacker's tile in a no-attack rectangle refuses");
	pvp_fighter elv_far = elv;
	elv_far.tile = {120, 120};
	pvp_fighter ares_far = ares;
	ares_far.tile = {121, 120};
	pvp_fighter elv_inside = elv;
	elv_inside.tile = {96, 96};
	expect(pvp_verdict_of(ares_far, elv_inside, &rect, false), v::refused, "the target's tile in a no-attack rectangle refuses");
	expect(pvp_verdict_of(ares_far, elv_far, &rect, false), v::lawful, "both outside the rectangle: lawful");
	expect(pvp_verdict_of(ares, elv, &jail, false), v::refused, "a whole-map no-attack area (y -10, the jails) refuses");
	expect(pvp_verdict_of(ares, elv, &middle, true), v::refused, "a party member is refused");
	expect(pvp_verdict_of(ares, gm, &middle, false), v::refused, "a GM or slate-invincible target is refused");
	expect(pvp_verdict_of(civilian, ares, &middle, false), v::refused, "a Civilian attacker is refused (no crusade flag)");
	expect(pvp_verdict_of(ares, civilian, &middle, false), v::refused, "an innocent Civilian target is refused");
	expect(pvp_verdict_of(ares, civilian_pk, &middle, false), v::lawful, "a criminal Civilian is lawful");
	expect(pvp_verdict_of(traveller, elv, &middle, false), v::refused, "a traveller attacker on an innocent is refused");
	pvp_fighter traveller_pk_target = elv;
	traveller_pk_target.pk = true;
	expect(pvp_verdict_of(traveller, traveller_pk_target, &middle, false), v::lawful, "a traveller attacker on a criminal is lawful");
	expect(pvp_verdict_of(ares, traveller, &elvine, false), v::refused, "an innocent traveller in a town is refused (BEGINNERTOWNPROTECT)");
	expect(pvp_verdict_of(ares, traveller, &middle, false), v::crime, "an innocent traveller outside the towns is a crime (d-169)");
	expect(pvp_verdict_of(ares, ares_mate, &aresden, false), v::refused, "an innocent of its side in their own town is refused (SAMESIDETOWNPROTECT, d-170)");
	expect(pvp_verdict_of(ares, ares_mate, &middle, false), v::crime, "an innocent of its side away from their town is a crime");
	expect(pvp_verdict_of(ares, ares_mate, &elvine, false), v::crime, "an innocent of its side in the enemy town is a crime");
	expect(pvp_verdict_of(ares, criminal_mate, &aresden, false), v::lawful, "a criminal of its side is lawful, in town too");
	expect(pvp_verdict_of(ares, ares_mate, &arena, false), v::lawful, "a fight zone makes any hit lawful (no penalty)");
	expect(pvp_verdict_of(ares, ares_mate, &bisle, false), v::lawful, "a map of type 1 (NoPenaltyNoReward) makes it lawful");

	pvp_settings settings;
	checks.expect(verdict_accepted(settings, 0.1, v::lawful) && !verdict_accepted(settings, 1.0, v::crime) && !verdict_accepted(settings, 1.0, v::refused),
		"pvp rules: lawful is always accepted; a crime never by default (pvp.allow_crimes false), even at aggression 1; refused never");
	settings.allow_crimes = true;
	checks.expect(verdict_accepted(settings, 0.9, v::crime) && !verdict_accepted(settings, 0.5, v::crime),
		"pvp rules: with allow_crimes a crime only from crime_min_aggression (0.85)");
}

static void check_pvp_switches(check_list& checks)
{
	using v = pvp_verdict::type;
	pvp_settings settings;
	checks.expect(may_start_fight(settings, 0.6, v::lawful, false, false) && may_start_fight(settings, 0.6, v::lawful, true, false),
		"pvp switches: by default a bot starts a lawful fight, with a player or another bot");
	checks.expect(!may_start_fight(settings, 0.1, v::lawful, false, false), "pvp switches: under min_aggression it never starts one");
	checks.expect(!may_start_fight(settings, 0.6, v::lawful, false, true), "pvp switches: not with a player on its cooldown");
	checks.expect(!may_start_fight(settings, 0.6, v::crime, false, false) && !may_start_fight(settings, 0.6, v::refused, false, false),
		"pvp switches: never a crime or a refused hit by default");
	settings.attack_bots = false;
	checks.expect(may_start_fight(settings, 0.6, v::lawful, false, false) && !may_start_fight(settings, 0.6, v::lawful, true, false),
		"pvp switches: attack_bots off stops fights with the host's bots only");
	settings.attack_bots = true;
	settings.start_fights = false;
	checks.expect(!may_start_fight(settings, 1.0, v::lawful, false, false), "pvp switches: start_fights off stops every fight it would start");
	const double line = pvp_line(settings, settings.answer_odds, 0.5, 0.5);
	checks.expect(answer_of(settings, 0.5, v::lawful, line, line) == pvp_answer::fight, "pvp switches: start_fights off still answers an attack");
}

static void check_pvp_level_gate(check_list& checks)
{
	const pvp_settings settings;
	checks.expect(settings.start_min_level == 80 && settings.start_full_level == 180, "pvp level gate: defaults are 80 and 180");
	checks.expect(pvp_level_readiness(settings, 40) == 0.0 && pvp_level_readiness(settings, 79) == 0.0,
		"pvp level gate: below start_min_level readiness is 0 (never starts), at aggression 1 too");
	const double at_80 = pvp_level_readiness(settings, 80);
	const double at_130 = pvp_level_readiness(settings, 130);
	checks.expect(at_80 > 0.0 && at_80 < at_130 && at_130 < pvp_level_readiness(settings, 179) && pvp_level_readiness(settings, 179) < 1.0,
		"pvp level gate: from start_min_level the readiness climbs", std::format("80: {:.3f}, 130: {:.3f}", at_80, at_130));
	checks.expect(pvp_level_readiness(settings, 180) == 1.0 && pvp_level_readiness(settings, 400) == 1.0, "pvp level gate: whole from start_full_level");
	checks.expect(start_line(settings, 1.0, 0.0, 0.0) / pvp_level_readiness(settings, 130) > 1.5 * start_line(settings, 1.0, 0.0, 0.0) / pvp_level_readiness(settings, 180),
		"pvp level gate: a level 130 bot needs more odds than a level 180 one");
	pvp_settings odd = settings;
	odd.start_full_level = 50;
	checks.expect(pvp_level_readiness(odd, 80) == 1.0 && pvp_level_readiness(odd, 79) == 0.0, "pvp level gate: a full level under the minimum counts as the minimum");
}

static void check_pvp_odds(check_list& checks, const game_data& data)
{
	const pvp_settings settings;
	const pvp_strength me{40, 20000.0, 1.0, 1};
	const pvp_strength weaker{40, 2000.0, 0.5, 1};
	const pvp_strength stronger{80, 200000.0, 1.0, 2};
	const double middling = start_line(settings, 0.5, 0.5, 0.0);
	const double weak_odds = pvp_odds(settings, me, weaker, 0.0, 0.0);
	const double strong_odds = pvp_odds(settings, me, stronger, 0.0, 0.0);
	checks.expect(weak_odds >= middling && strong_odds < pvp_line(settings, settings.answer_odds, 0.95, 0.05),
		"pvp odds: a weaker, wounded target beats a middling bot's start line; a much stronger one with a friend is under even the boldest answer line",
		std::format("weaker {:.2f} vs line {:.2f}, stronger {:.3f}", weak_odds, middling, strong_odds));
	checks.expect(std::abs(pvp_odds(settings, me, me, 0.0, 0.0) - 1.0) < 1e-9, "pvp odds: an equal match reads 1");
	checks.expect(pvp_odds(settings, me, me, 0.0, 3.0) < 1.0 && pvp_odds(settings, me, me, 3.0, 0.0) > 1.0,
		"pvp odds: losses to a player lower the odds against them, wins raise them");
	checks.expect(pvp_odds(settings, {40, 0.0, 1.0, 3}, {40, 0.0, 1.0, 1}, 0.0, 0.0) > 1.0, "pvp odds: friends round it raise its odds");
	checks.expect(start_line(settings, 0.9, 0.2, 0.0) < middling && middling < start_line(settings, 0.1, 0.8, 0.0),
		"pvp lines: an aggressive, careless bot needs less than a middling one, a timid, careful one more");
	checks.expect(start_line(settings, 0.9, 0.5, 2.0) < start_line(settings, 0.9, 0.5, 0.0) && start_line(settings, 0.1, 0.5, 2.0) > start_line(settings, 0.1, 0.5, 0.0),
		"pvp lines: a grudge lowers an aggressive bot's start line (it seeks them) and raises a timid one's (it avoids them)");
	checks.expect(std::abs(estimate_hp_share(50, 100, 10, 10) - 0.5) < 1e-9 && estimate_hp_share(1000, 100, 10, 10) >= 0.05,
		"pvp odds: half its max HP seen in damage reads a half-hurt target; never under 0.05");

	// A target's HP reads from recent damage only (pvp.damage_window_ms): players drink and heal, so a strong player hit long ago is whole
	seen_entity hit;
	for (std::size_t i = 0; i < damage_ring::kept + 4; ++i) hit.recent_damage.add(static_cast<bot_time>(1000 * i), 10);
	const bot_time last_hit = 1000 * static_cast<bot_time>(damage_ring::kept + 3);
	const int window = settings.damage_window_ms;
	const int recent = hit.damage_since(last_hit - window);
	const int long_after = hit.damage_since(last_hit + 60000 - window);
	checks.expect(recent == 10 * (window / 1000 + 1) && long_after == 0 && hit.damage_since(0) == 10 * static_cast<int>(damage_ring::kept),
		"pvp odds: a target's damage counts only within damage_window_ms (and the last 16 hits); a minute later none",
		std::format("{} recent, {} a minute on", recent, long_after));
	checks.expect(estimate_hp_share(long_after, 100, 10, 10) == 1.0 && estimate_hp_share(recent, 100, 10, 10) < 1.0,
		"pvp odds: so a player hit long ago reads at full HP, not nearly dead (the bait the review found)");

	// The target's level is read from its gear and the map, never seen
	const item_info* gated = nullptr;
	for (const auto& [id, item] : data.items())
	{
		if (item.equip_pos > 0 && item.level_requirement > 1 && item.level_requirement < 200 && id < 32767) { gated = &item; break; }
	}
	if (!gated)
	{
		checks.expect(false, "pvp odds: world.db holds a worn item with a level requirement");
		return;
	}
	std::array<std::int16_t, 8> gear{};
	gear[5] = static_cast<std::int16_t>(gated->id);
	map_info capped = pvp_map("middleland");
	capped.upper_level_limit = 1000;
	capped.level_limit = 0;
	checks.expect(estimate_level(data, gear, 1, &capped) == gated->level_requirement && estimate_level(data, {}, 30, &capped) == 30,
		"pvp odds: a target's level is its gear's level requirement when above the bot's own, else taken as the bot's",
		std::format("{} needs level {}", gated->name, gated->level_requirement));
	capped.upper_level_limit = 20;
	capped.level_limit = 10;
	checks.expect(estimate_level(data, {}, 5, &capped) == 10 && estimate_level(data, {}, 50, &capped) == 20,
		"pvp odds: the map's level band bounds the estimate");
	checks.expect(gear_value(data, gear) == gated->sell_price && gear_value(data, {}) == 0.0, "pvp odds: gear value sums the worn sell prices");
}

static void check_pvp_answers(check_list& checks)
{
	using v = pvp_verdict::type;
	pvp_settings settings;
	const double line = pvp_line(settings, settings.answer_odds, 0.5, 0.5);
	checks.expect(answer_of(settings, 0.5, v::lawful, line * 1.2, line) == pvp_answer::fight, "pvp answer: an enemy it can beat is fought back");
	checks.expect(answer_of(settings, 0.5, v::lawful, line * 0.5, line) == pvp_answer::flee, "pvp answer: an enemy too strong is run from");
	checks.expect(answer_of(settings, 0.9, v::crime, line * 5.0, line) == pvp_answer::flee,
		"pvp answer: an innocent of its side who hits it is run from, however weak: killing them is still a crime (no self-defence in 2.20)");
	settings.allow_crimes = true;
	checks.expect(answer_of(settings, 0.9, v::crime, line * 5.0, line) == pvp_answer::fight && answer_of(settings, 0.5, v::crime, line * 5.0, line) == pvp_answer::flee,
		"pvp answer: with allow_crimes only an aggressive bot fights such an attacker back");
	checks.expect(answer_of(settings, 1.0, v::refused, 100.0, line) == pvp_answer::flee, "pvp answer: one it cannot hit back is run from");
}

static void check_pvp_grudges(check_list& checks, const bot_config& config, const std::filesystem::path& config_dir)
{
	const double memory = 3600.0;
	std::vector<grudge_record> grudges;
	grudge_for(grudges, "Raider", 100.0, memory).kills += 1.0;
	grudge_for(grudges, "raider", 100.0, memory).attacks += 1.0;
	checks.expect(grudges.size() == 1 && std::abs(grudge_weight(grudges[0], 100.0, memory) - 3.0) < 1e-9,
		"pvp grudges: one record per player, case blind; weight = attacks + 2 x kills");
	checks.expect(std::abs(grudge_weight(grudges[0], 100.0 + memory, memory) - 3.0 / std::exp(1.0)) < 1e-9,
		"pvp grudges: a grudge fades by e every grudge_memory_hours of play, like the death memory");
	forget_old_grudges(grudges, 100.0 + memory * 10.0, memory, 30);
	checks.expect(grudges.empty(), "pvp grudges: one faded under 0.05 is forgotten");
	for (int i = 0; i < 5; ++i) grudge_for(grudges, std::format("p{}", i), 10.0 * i, memory).attacks = 1.0;
	forget_old_grudges(grudges, 40.0, memory, 3);
	checks.expect(grudges.size() == 3 && !find_grudge(grudges, "p0") && find_grudge(grudges, "p4"), "pvp grudges: past max_grudges the stalest go");

	// Kept across a relog: a round trip through a brain file of its own in a scratch folder (never the live brains)
	const std::filesystem::path dir = config_dir / "brain-check-pvp";
	bot_knowledge written("brain-check-pvp", 2, config.brain);
	written.grudges() = {{"Raider", 1.5, 2.0, 0.25, 3600.5, 1765000300}, {"Other", 1.0, 0.0, 1.0, 10.0, 1765000400}};
	const bool saved = written.save(dir);
	bot_knowledge read("brain-check-pvp", 2, config.brain);
	const bool loaded = read.load(dir);
	checks.expect(saved && loaded && read.grudges() == written.grudges(), "pvp grudges: names, counts and times survive a save and a load");
	checks.expect(read.traits().aggression >= config.brain.personality.aggression.min && read.traits().aggression <= config.brain.personality.aggression.max
		&& read.traits() == written.traits(), "pvp disposition: aggression is dealt from the seed in its range, the same on every load",
		std::format("aggression {:.2f}", read.traits().aggression));
	std::error_code ec;
	std::filesystem::remove(dir / "brain-check-pvp.json", ec);
	std::filesystem::remove(dir, ec);
}

static void check_pvp_wire(check_list& checks)
{
	// A player's swing at the bot's own tile (an attack entry names the target tile relative to the attacker) stamps them as hitting it;
	// a cast is stamped; the body names the PvP standing and the gear
	constexpr std::uint16_t own_id = 7;
	constexpr std::uint16_t raider_id = 12;
	const tile_pos self{100, 100};
	hb::net::entity_entry body;
	body.op = hb::net::entity_op::appear;
	body.kind = hb::shared::entity_kind::player;
	body.object_id = raider_id;
	body.pos = {102, 100};
	body.has_body = true;
	std::memcpy(body.player_body.name, "Raider", 6);
	body.player_body.status.citizen = true;
	body.player_body.status.aresden = false;
	body.player_body.status.pk = true;
	body.player_body.status.hunter = false;
	body.player_body.appearance.weapon_item_id = 15;
	hb::net::entity_entry swing;
	swing.op = hb::net::entity_op::attack;
	swing.kind = hb::shared::entity_kind::player;
	swing.object_id = raider_id;
	swing.attack.target_dx = -2;
	swing.attack.target_dy = 0;
	hb::net::entity_entry cast;
	cast.op = hb::net::entity_op::magic;
	cast.kind = hb::shared::entity_kind::player;
	cast.object_id = raider_id;
	std::vector<char> message;
	hb::net::PacketHeader header{};
	header.msg_id = hb::shared::net::MsgId::EntityUpdates;
	header.msg_type = 3;
	const char* head = reinterpret_cast<const char*>(&header);
	message.insert(message.end(), head, head + sizeof(header));
	for (const auto& e : {body, swing, cast})
	{
		hb::net::entity_entry_bytes bytes{};
		const std::size_t used = hb::net::encode_entity_entry(e, bytes);
		message.insert(message.end(), bytes.begin(), bytes.begin() + used);
	}
	world_view view;
	view.reset(own_id, self);
	view.apply_entity_updates(message.data(), message.size());
	const seen_entity* raider = view.find(raider_id);
	checks.expect(raider && raider->hit_me_ms && raider->cast_ms && raider->active_ms,
		"pvp wire: a player's swing at its tile from 2 tiles stamps them as hitting it; a cast is stamped; both stamp it active (HH-0767)");
	checks.expect(raider && raider->name == "Raider" && raider->side == "elvine" && raider->pk && !raider->hunter && raider->gear[5] == 15,
		"pvp wire: the body names the player's side, criminal and Civilian flags and worn weapon");
}

/// <summary>HH-0767: a player's step stamps active_ms through world_view::place; a repeat of its tile does not.</summary>
static void check_player_active_stamp(check_list& checks)
{
	constexpr std::uint16_t own_id = 7;
	constexpr std::uint16_t walker_id = 13;
	world_view view;
	view.reset(own_id, {100, 100});
	const auto send = [&](hb::net::entity_op::type op, std::int16_t x, std::int16_t y)
	{
		hb::net::entity_entry entry;
		entry.op = op;
		entry.kind = hb::shared::entity_kind::player;
		entry.object_id = walker_id;
		entry.pos = {x, y};
		std::vector<char> message;
		hb::net::PacketHeader header{};
		header.msg_id = hb::shared::net::MsgId::EntityUpdates;
		header.msg_type = 1;
		const char* head = reinterpret_cast<const char*>(&header);
		message.insert(message.end(), head, head + sizeof(header));
		hb::net::entity_entry_bytes bytes{};
		const std::size_t used = hb::net::encode_entity_entry(entry, bytes);
		message.insert(message.end(), bytes.begin(), bytes.begin() + used);
		view.apply_entity_updates(message.data(), message.size());
	};
	send(hb::net::entity_op::move, 102, 100);
	const seen_entity* walker = view.find(walker_id);
	const bool placed = walker && !walker->active_ms;
	send(hb::net::entity_op::move, 102, 100);
	walker = view.find(walker_id);
	const bool repeat_idle = walker && !walker->active_ms;
	send(hb::net::entity_op::move, 103, 100);
	walker = view.find(walker_id);
	checks.expect(placed && repeat_idle && walker && walker->tile == tile_pos{103, 100} && walker->active_ms,
		"pvp wire (HH-0767): a player entering view or repeating its tile is not active; a step to another tile stamps it active");
}

static void check_pvp_slip(check_list& checks, const bot_config& config)
{
	const pvp_settings settings;
	const wits bright{1.0, config.brain.intelligence};
	std::mt19937 random(7);
	const std::mt19937 before = random;
	bool same = true;
	for (int i = 0; i < 1000; ++i) same = same && misjudged_odds(settings, 1.0, bright, random) == 1.0;
	checks.expect(same && random == before, "pvp slip: at intelligence 1 the odds are read true and nothing is drawn");
	const wits novice{0.0, config.brain.intelligence};
	int slips = 0;
	bool bounded = true;
	for (int i = 0; i < 1000; ++i)
	{
		const double odds = misjudged_odds(settings, 1.0, novice, random);
		if (odds != 1.0) ++slips;
		bounded = bounded && odds >= 1.0 && odds <= settings.misjudge_gross + 1e-9;
	}
	checks.expect(slips > 0 && bounded, "pvp slip: a new player sometimes reads a target as easier, by at most misjudge_gross",
		std::format("{} slips in 1000", slips));
}

void check_pvp(check_list& checks, const game_data& data, const bot_config& config, const std::filesystem::path& config_dir)
{
	check_pvp_rules(checks);
	check_pvp_switches(checks);
	check_pvp_level_gate(checks);
	check_pvp_odds(checks, data);
	check_pvp_answers(checks);
	check_pvp_grudges(checks, config, config_dir);
	check_pvp_wire(checks);
	check_player_active_stamp(checks);
	check_pvp_slip(checks, config);
	// The real map rows: the shops refuse, the towns are their side's, the jails are whole-map no-attack areas
	const map_info* shop = data.world().find_map("bsmith_1");
	const map_info* town = data.world().find_map("aresden");
	const map_info* jail = data.world().find_map("arejail");
	checks.expect(shop && !shop->attack_enabled && town && town->attack_enabled && town->location == "aresden" && !town->no_attack.empty()
		&& jail && in_no_attack(*jail, {50, 50}), "pvp maps: world.db's attack_enabled, locations and no-attack areas are read",
		std::format("aresden has {} no-attack areas", town ? town->no_attack.size() : 0));
}

void check_pvp_config(check_list& checks, const std::filesystem::path& config_dir)
{
	// d-167: the pvp keys are written with their defaults on a first run, read when tuned and range-checked
	const std::filesystem::path dir = config_dir / "brain-check-pvp-config";
	std::error_code ec;
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::create_directories(dir, ec);
	const auto created = load_or_create_config(dir);
	std::string written;
	{
		std::ifstream in(dir / "bots.json", std::ios::binary);
		written.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	const auto load = [&dir](std::string_view text)
	{
		{
			std::ofstream out(dir / "bots.json", std::ios::binary | std::ios::trunc);
			out << text << '\n';
		}
		return load_or_create_config(dir);
	};
	const auto tuned = load("{\"pvp\": {\"start_fights\": false, \"attack_bots\": false, \"allow_crimes\": true, \"start_odds\": 2.5, \"grudge_memory_hours\": 12, "
		"\"damage_window_ms\": 5000, \"hit_landing_ms\": 800}}");
	const auto bad_scan = load("{\"pvp\": {\"scan_ms\": 0}}");
	const auto bad_window = load("{\"pvp\": {\"damage_window_ms\": 0}}");
	const auto bad_slip = load("{\"pvp\": {\"misjudge_mild\": 3.0, \"misjudge_gross\": 2.0}}");
	const auto bad_trait = load("{\"brain\": {\"personality\": {\"aggression\": [0.2, 1.5]}}}");
	const pvp_settings defaults;
	const bool created_ok = created && created->pvp.start_fights && created->pvp.attack_bots && !created->pvp.allow_crimes
		&& created->pvp.start_odds == defaults.start_odds && written.find("\"pvp\"") != std::string::npos
		&& written.find("\"start_fights\"") != std::string::npos && written.find("\"aggression\"") != std::string::npos;
	const bool tuned_ok = tuned && !tuned->pvp.start_fights && !tuned->pvp.attack_bots && tuned->pvp.allow_crimes && tuned->pvp.start_odds == 2.5
		&& tuned->pvp.grudge_memory_hours == 12.0 && tuned->pvp.damage_window_ms == 5000 && tuned->pvp.hit_landing_ms == 800;
	checks.expect(created_ok && tuned_ok && !bad_scan && !bad_window &&!bad_slip && !bad_trait, "pvp config: a first run writes the pvp keys (start_fights and "
		"attack_bots on, allow_crimes off) and the aggression range; tuned keys are read (damage_window_ms and hit_landing_ms too); a scan_ms or damage_window_ms of 0, a mild slip above the gross one or "
		"an aggression range past 1 fails the load");
	std::filesystem::remove(dir / "bots.json", ec);
	std::filesystem::remove(dir, ec);
}

} // namespace hb::bot_host
