// bot_pvp.h: a bot's choice of fights with players (HH-0672, d-168): the 2.20 rules of who may hit whom where and what a kill costs
// (d-169, d-170), the odds a bot reads, the lines its disposition draws, and its grudges. Pure: --brain-check runs it without a server.

#pragma once

#include "bot_config.h"
#include "bot_intelligence.h"
#include "bot_knowledge.h"
#include "bot_map.h"
#include "bot_world_db.h"
#include <array>
#include <cstdint>
#include <random>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

class game_data;

/// <summary>A player as the PvP rules read them: side, criminal, Civilian, untouchable and where they stand.</summary>
/// <tags>pvp, rules</tags>
struct pvp_fighter
{
	std::string_view side = "none";   // aresden, elvine or none (a traveller)
	bool pk = false;                  // a PK count above 0
	bool hunter = false;              // a Civilian (2.20 hunter mode, d-170)
	bool untouchable = false;         // a GM or slate-invincible
	tile_pos tile;
};

/// <summary>What hitting a player would be, under 2.20 (d-169, USA build d-170).</summary>
/// <tags>pvp, rules, crime</tags>
namespace pvp_verdict
{
	enum type : std::uint8_t
	{
		refused,   // the server lets no hit land, or the target is protected: never
		lawful,    // an enemy, a criminal, or a fight zone: no crime
		crime,     // the kill raises its PK count (an innocent of its own side, an innocent traveller), away from its own town
	};
}

std::string_view pvp_verdict_name(pvp_verdict::type verdict);

/// <summary>Whether a tile lies in one of the map's no-attack areas (map.cpp setup_no_attack_area: a rectangle with y above 0 covers x..x+w,
/// y..y+h; y == -10 the whole map).</summary>
/// <tags>pvp, rules, safe zone</tags>
bool in_no_attack(const map_info& map, tile_pos tile);

/// <summary>Whether a player stands in their own town as 2.20 reads it (Game.cpp, m_iIsOnTown = DEF_NONPK): a citizen on a map whose location
/// is their side's town, a traveller on any map of aresden or elvine.</summary>
/// <tags>pvp, rules, town</tags>
bool in_own_town(const map_info& map, const pvp_fighter& player);

/// <summary>What the attacker hitting the target would be on this map (nullptr: a map it does not know, refused).</summary>
/// <tags>pvp, rules, crime</tags>
/// <remarks>In order (2.20 sources, our server's lines in .claude/scratch/researcher/hh0672/pvp.md):
/// - refused: no attack on the map (attack_enabled), either tile in a no-attack area, a party member, an untouchable target, a Civilian
///   attacker or an innocent Civilian target (the bot has no crusade flag, so the crusade exception never applies), a traveller attacker
///   on an innocent, an innocent traveller in a town (DEF_BEGINNERTOWNPROTECT), an innocent of the attacker's side in their own town
///   (DEF_SAMESIDETOWNPROTECT, d-170).
/// - lawful: a fight zone or a map of type 1 (no penalty, no reward), a criminal target, a citizen of the other town (_bGetIsPlayerHostile).
/// - crime: anyone else, an innocent traveller included (d-169: 2.20 counts it). 2.20 (USA, d-170) jails only a crime on a map of the
///   attacker's own town, and there both kinds of innocent are protected (refused above), so a crime the rules let it try never jails.
/// The edge band where the server refuses attacks too is never walkable, so no player stands in it.</remarks>
pvp_verdict::type pvp_verdict_of(const pvp_fighter& attacker, const pvp_fighter& target, const map_info* map, bool same_party);

/// <summary>Whether a bot of this aggression would do it: lawful always; a crime only with pvp.allow_crimes and aggression at
/// crime_min_aggression; never refused.</summary>
/// <tags>pvp, rules, disposition</tags>
bool verdict_accepted(const pvp_settings& settings, double aggression, pvp_verdict::type verdict);

/// <summary>Whether a bot may start a fight with this player at all: the hoster's start_fights, aggression at min_aggression, the player not
/// on its cooldown, a bot of the host only with attack_bots, and verdict_accepted. Answering an attack reads none of the switches.</summary>
/// <tags>pvp, rules, disposition, switches</tags>
bool may_start_fight(const pvp_settings& settings, double aggression, pvp_verdict::type verdict, bool target_is_bot, bool cooling);

/// <summary>How ready a bot of this level is to start a fight (d-209: "PVP should only really happen when above level 80"): 0 below
/// start_min_level (never), then (level - start_min_level + 1) / (start_full_level - start_min_level + 1), 1 from start_full_level up.</summary>
/// <tags>pvp, rules, level, disposition</tags>
/// <remarks>The start line is divided by it (start_line / readiness), so a half-ready bot needs twice the odds; self-defence (answering an
/// attack, running) never reads it. A start_full_level under start_min_level counts as equal to it.</remarks>
double pvp_level_readiness(const pvp_settings& settings, int level);

/// <summary>One side of a fight as the odds read it.</summary>
/// <tags>pvp, odds</tags>
struct pvp_strength
{
	int level = 1;            // the bot's own; a target's as estimate_level reads it
	double gear = 0.0;        // the worn items' summed sell price (gear_value)
	double hp_share = 1.0;    // HP over max: the bot's own; a target's from the damage seen on it
	int side_count = 1;       // fighters on its side within numbers_radius, itself included
};

/// <summary>The summed sell prices of the worn items (ids 0 or unknown count nothing).</summary>
/// <tags>pvp, odds, gear</tags>
double gear_value(const game_data& data, const std::array<std::int16_t, 8>& gear);

/// <summary>A target's level as a player reads it, never seen on the wire: the bot's own level, raised to the highest level requirement of
/// the gear it wears and to the map's minimum level, lowered to the map's maximum.</summary>
/// <tags>pvp, odds, level</tags>
/// <remarks>Its limit: below the bot's own level it never reads a target, so a weaker player whose gear asks no more than the bot's level
/// reads as the bot's equal on level, and its gear alone (gear_value, gear_weight) shows the difference. The odds are cautious that way: a
/// bot overrates a weak player, never underrates a strong one whose gear names its level.</remarks>
int estimate_level(const game_data& data, const std::array<std::int16_t, 8>& gear, int own_level, const map_info* map);

/// <summary>A target's HP share from the damage seen on it: 1 - damage / its max HP, taken as the bot's own max HP scaled by the levels; at
/// least 0.05.</summary>
/// <tags>pvp, odds, hp</tags>
double estimate_hp_share(int damage_seen, int own_max_hp, int own_level, int target_level);

/// <summary>The odds of the bot (me) against them: (levels)^level_weight x (1 + gear / gear_price_unit)^gear_weight x (HP shares)^hp_weight x
/// (side counts)^numbers_weight x ((1 + wins) / (1 + losses))^record_weight, each ratio mine over theirs. Above 1 the bot is the stronger.</summary>
/// <tags>pvp, odds</tags>
double pvp_odds(const pvp_settings& settings, const pvp_strength& me, const pvp_strength& them, double wins, double losses);

/// <summary>The odds line for a bot's disposition: base x exp(caution_weight x (caution - 0.5) - aggression_weight x (aggression - 0.5)).</summary>
/// <tags>pvp, disposition</tags>
double pvp_line(const pvp_settings& settings, double base, double aggression, double caution);

/// <summary>The start line with a grudge of this weight: pvp_line(start_odds) x exp(-grudge_seek x grudge x 2 x (aggression - 0.5)), lower
/// (seeks them) for an aggressive bot, higher (avoids them) for a timid one.</summary>
/// <tags>pvp, disposition, grudge</tags>
double start_line(const pvp_settings& settings, double aggression, double caution, double grudge);

/// <summary>The odds as the bot reads them now: a slip (wits) reads them misjudge_mild (a bright bot) up to misjudge_gross (a new player)
/// times better. Intelligence 1 draws nothing.</summary>
/// <tags>pvp, odds, intelligence, mistakes</tags>
double misjudged_odds(const pvp_settings& settings, double odds, const wits& mind, std::mt19937& random);

/// <summary>How a bot answers a player's attack.</summary>
/// <tags>pvp, answer</tags>
namespace pvp_answer
{
	enum type : std::uint8_t
	{
		fight,
		flee,
	};
}

/// <summary>Fight back when the bot may (verdict_accepted: self-defence is no exemption, a kill of an innocent of its side is a crime under
/// 2.20) and its odds reach line; else flee.</summary>
/// <tags>pvp, answer</tags>
pvp_answer::type answer_of(const pvp_settings& settings, double aggression, pvp_verdict::type verdict, double odds, double line);

/// <summary>A grudge's counts faded to play_seconds (by e every memory_seconds since its own play_seconds), stamped with it.</summary>
/// <tags>pvp, grudge</tags>
void fade_grudge(grudge_record& grudge, double play_seconds, double memory_seconds);

/// <summary>A grudge's weight at play_seconds without changing it: its attacks plus twice its kills, faded.</summary>
/// <tags>pvp, grudge</tags>
double grudge_weight(const grudge_record& grudge, double play_seconds, double memory_seconds);

/// <summary>The record of a player, case blind; nullptr when it remembers none.</summary>
const grudge_record* find_grudge(const std::vector<grudge_record>& grudges, std::string_view name);

/// <summary>The record of a player faded to play_seconds, created when it remembers none.</summary>
grudge_record& grudge_for(std::vector<grudge_record>& grudges, std::string_view name, double play_seconds, double memory_seconds);

/// <summary>Forgets grudges whose every count faded under 0.05, then the stalest past max_kept.</summary>
void forget_old_grudges(std::vector<grudge_record>& grudges, double play_seconds, double memory_seconds, int max_kept);

} // namespace hb::bot_host
