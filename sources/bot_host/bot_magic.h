// bot_magic.h: magic (HH-0668): which spells a mage learns at the wizard tower, which it casts at a monster, the server's cast and hit
// chances, and the cast itself (precast, the cast's frames, the release, its answer). The decisions are pure (--brain-check runs them on
// made-up characters against the real game data); spell_caster drives one cast on the session. Every behaviour number comes from
// bots.json's magic section (d-167).

#pragma once

#include "bot_clock.h"
#include "bot_config.h"
#include "bot_intelligence.h"
#include "bot_knowledge.h"
#include "bot_map.h"
#include "bot_pack.h"
#include "bot_planner.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace hb::bot_host
{

class bot_session;
class world_view;
class game_data;
struct bot_character;
struct item_info;
struct magic_info;
struct map_info;
struct npc_info;

/// <summary>The fixed ids a mage's errands and escapes look for (magic_configs).</summary>
namespace spell_id
{
	constexpr int recall = 12;   // Teleport (8): to the town or farm, as the scroll (teleport_handler.cpp)
}

/// <summary>The npc_configs id of the wizard tower's sorcerer (world.db map_npcs: one in wzdtwr_1 and wzdtwr_2).</summary>
constexpr int tower_keeper = 57;

/// <summary>The wizard tower of a town: wzdtwr_1 for aresden, wzdtwr_2 for elvine; empty for any other. The server lets a spell be
/// bought only on a map named wzdtwr (player_modes.cpp m_is_inside_wizard_tower; magic_manager.cpp request_study_magic_handler).</summary>
/// <tags>magic, wizard tower</tags>
std::string_view tower_of(std::string_view town);

/// <summary>The kinds of a Protect spell (its value4; MagicEffectOn's effect while it holds).</summary>
namespace protect_kind
{
	constexpr int none = 0;
	constexpr int arrows = 1;
	constexpr int magic = 2;
	constexpr int defense_shield = 3;
	constexpr int great_defense_shield = 4;
	constexpr int absolute_magic = 5;
}

/// <summary>What a bot uses a spell for.</summary>
/// <tags>magic, spells</tags>
namespace spell_role
{
	enum type : std::uint8_t
	{
		none,      // not cast by bots
		attack,    // DamageSpot (1), DamageArea (3), DamageAreaNoSpot (21)
		heal,      // HpUpSpot (2)
		stamina,   // SpUpSpot (6), SpUpArea (7): Staminar Recovery (23) and Great Staminar Recovery (28), cast on itself on the road (HH-0718)
		shield,    // Protect (11) of kind 3 or 4: the defence shield (kinds 1, 2 and 5 guard against arrows and magic)
		recall,    // the recall spell
	};
}

/// <summary>A spell's role for a bot (see spell_role).</summary>
spell_role::type role_of(const magic_info& spell);

/// <summary>Whether a spell hits an area round its target (DamageArea, DamageAreaNoSpot), and the area's half width (max of value2 and
/// value3, magic_manager.cpp player_magic_damage_area); 0 for a spot spell.</summary>
int area_reach(const magic_info& spell);

/// <summary>A spell's average damage to the monster it is aimed at, before resistance: the spot dice (value4 x (value5 + 1) / 2 + value6)
/// for DamageSpot and DamageArea, plus the area dice (values 7-9) on the same tile for DamageArea and DamageAreaNoSpot, each raised by
/// MAG / 3.3 percent (combat_manager.cpp effect_damage_spot, effect_damage_spot_damage_move). 0 for a spell that does no damage.</summary>
/// <tags>magic, damage</tags>
double spell_damage(const magic_info& spell, int mag);

/// <summary>The server's chance that a cast of this spell goes off (magic_manager.cpp player_magic_cast_chance): the Magic skill
/// (skill 4, at least 1) over 100 times the circle's base (300 for circle 1 down to 40), plus (INT - 50) / 2 above 50, less the
/// circle's level penalty (more when the circle is above level / 10, plus 5 a circle below it); weather and weapons aside. 0..1.</summary>
/// <tags>magic, cast chance</tags>
double cast_chance(const bot_character& character, const magic_info& spell);

/// <summary>The server's chance that a monster does not resist the spell (combat_manager.cpp check_resisting_magic_success, magic_manager.cpp
/// player_magic_power): hit ratio = the Magic skill + (MAG - 50) above 50, with the same circle penalty; then hit / resist x 50 percent,
/// held within the server's min and max hit ratios (settings mirror them). 0..1.</summary>
/// <tags>magic, hit chance, resist</tags>
double spell_hit_chance(const magic_settings& settings, const bot_character& character, const magic_info& spell, const npc_info& npc);

/// <summary>The gap a cast needs between two releases (or a swing and a release): release_gap_ms, never below the server's 1000 ms
/// plus a tick of margin (magic_manager.cpp player_magic_gate refuses a release sooner, with a security warning).</summary>
bot_time release_gap(const magic_settings& settings);

/// <summary>The casts at a target with no damage entry before it is left: ceil(dry_cast_hits / landing_chance), landing_chance being
/// cast chance x hit chance (at least 0.05), so fizzles and resists the chances expect never end a fight.</summary>
int dry_cast_limit(const magic_settings& settings, double landing_chance);

/// <summary>The time one cast takes, precast to precast: the cast's frames plus the release jitter on average, never below the release
/// gap. What a fight by spell is timed by.</summary>
bot_time cast_cycle_ms(const magic_settings& settings, bot_time cast_frames_ms);

/// <summary>The share of casts a hit cuts off (HH-0739): interrupted of casts answered in the window, blended with interrupt_prior_share
/// counted as interrupt_prior_casts casts so a few casts do not swing it. 0..1.</summary>
/// <tags>magic, interrupt</tags>
double interrupt_share(const magic_settings& settings, int interrupted, int casts);

/// <summary>The cast cycle a kill-time estimate counts (HH-0739): cast_cycle over the share of casts a hit leaves uncut, never over
/// 1 / min_landed_share. A cast a hit cut off adds a cycle and does no damage.</summary>
/// <tags>magic, interrupt, estimate</tags>
bot_time landed_cast_cycle_ms(const magic_settings& settings, bot_time cast_cycle, double share);

/// <summary>The monster that would cut a precast off (HH-0739): one next to the caster, or one closing in or attacking that arrives within
/// the precast (precast_ms x closing_tiles_per_second tiles of walking); with interrupt_back_off_tiles more tiles for any monster when
/// the interrupt share is at or above interrupt_back_off_share. The nearest such one's tile, nullopt when the field is clear.</summary>
/// <tags>magic, interrupt, precast</tags>
std::optional<tile_pos> precast_threat(const magic_settings& settings, const std::vector<pack_npc>& pack, tile_pos self, double share, bot_time precast_ms);

/// <summary>The pack a precast checks (HH-0739): without the target itself once the caster stands at its cast distance or farther. The
/// target is what the cast is for; stepping back from it would only walk the caster out of its cast distance and back.</summary>
/// <tags>magic, interrupt, precast</tags>
std::vector<pack_npc> pack_without_own_target(const std::vector<pack_npc>& pack, std::uint16_t target_id, tile_pos self, int cast_distance);

/// <summary>Whether an attack spell cast from this tile is refused (HH-0739): the tile is in a no-attack area of the map (the server drops
/// a damage spell silently there, magic_manager.cpp player_magic_power). False without a map row.</summary>
/// <tags>magic, no-attack, world.db</tags>
bool attack_spell_refused_at(const map_info* map, tile_pos tile);

/// <summary>Whether the character knows a spell id (its magic mastery list).</summary>
bool knows_spell(const bot_character& character, int id);

/// <summary>Whether a mage casts at all: a mage build that knows an attack spell.</summary>
bool is_caster(const game_data& data, const bot_character& character, build_kind build);

/// <summary>The spell to learn next: the first of learn_order it does not know with a magic_configs row, sold by the tower (gold_cost 0 or
/// more), its INT at the spell's int_limit and cast_chance at min_cast_chance; a shield only for a citizen (the server takes a traveller's
/// mana and puts up no shield, magic_manager.cpp player_magic_protect); a mage build only (the server refuses a cast with a weapon or shield in hand, player_magic_gate, so a
/// warrior uses no magic). nullopt when none. Gold is the caller's (can_afford_spell): a bot saves for this one rather than buy a later
/// one.</summary>
/// <tags>magic, learning, wizard tower</tags>
std::optional<int> next_spell_to_learn(const magic_settings& settings, const game_data& data, const bot_character& character, build_kind build);

/// <summary>Whether a bot carrying gold can pay the tower for a spell and keep learn_gold_reserve. The tower charges the price as it is,
/// from the gold carried (no CHR discount, the bank aside).</summary>
bool can_afford_spell(const magic_settings& settings, const magic_info& spell, std::int64_t gold);

/// <summary>An attack spell chosen for a monster: its id, mana, expected damage a cast (after the cast and hit chances) and the casts it
/// expects to need.</summary>
struct spell_choice
{
	int magic_id = -1;
	int mana = 0;
	double damage = 0.0;      // average damage a cast, cast chance and hit chance included
	int casts = 0;            // to kill a monster of its average HP
};

/// <summary>The attack spell to cast at a monster: among the known attack spells it has the mana for, whose cast_chance reaches
/// min_cast_chance (an area spell only when area_ok and area_spells), the fewest casts to kill a monster of its average HP, then the
/// least mana for that kill (kill time first, then mana: HH-0668's kill time per MP). Spells tied on casts go to the harder hitter while
/// the MP covers thrift_below_cover kills of it (HH-0748), else to the cheaper kill. nullopt when none.</summary>
/// <tags>magic, spell choice, target</tags>
std::optional<spell_choice> choose_attack_spell(const magic_settings& settings, const game_data& data, const bot_character& character,
	const npc_info& npc, bool area_ok);

/// <summary>A monster in view other than an area cast's target (HH-0748 step 3): where it stands, whether a player fights it (a veto), its
/// HP left and its best hit.</summary>
struct area_neighbour
{
	tile_pos tile;
	bool contested = false;   // another player's fight (a sign of theirs within courtesy_ms, or one standing next to it): a veto
	int hp_left = 1;
	int max_damage = 0;
	bool prey = true;         // false for a guard, a shopkeeper, a boss, a summon or a kind the data does not know: a veto, never a target
};

/// <summary>What an area cast at aim would touch: vetoed, or the HP left of each monster inside the square.</summary>
struct area_square
{
	bool vetoed = false;
	std::vector<int> hp_left;   // each splashed monster, the target not among them
};

/// <summary>The area square of a cast aimed at aim (HH-0748 step 3, replacing the monster half of area_clear). A player within reach +
/// clearance of aim, or a contested or non-prey monster, vetoes it; so does a splashed pack whose best hits sum to threat_budget or more (a splash must
/// not pull a pack into the break-off). Other monsters within reach are splashed and counted; those past it are not touched.</summary>
/// <tags>magic, area, veto</tags>
area_square scan_area(tile_pos aim, int reach, int clearance, const std::vector<tile_pos>& players, const std::vector<area_neighbour>& monsters,
	double threat_budget);

/// <summary>The expected damage of one area cast over a group: own on the target and ring on each other monster, each capped at its HP left.</summary>
double group_damage(double own, double ring, double target_hp_left, const std::vector<int>& others_hp_left);

/// <summary>An area spell chosen over a group, and the monsters in its square (the target included).</summary>
struct group_choice
{
	spell_choice choice;
	int targets = 1;
};

/// <summary>The area spell to cast when other monsters stand in its square (HH-0748 step 3): each known area spell scored by its expected
/// damage over the target (spot and ring dice, capped at target_hp_left) and every other monster (ring dice, capped at its HP left, at the target's
/// cast and hit chance). The best total wins over the best single-target spell when it exceeds that damage by area_min_gain, or when
/// area_min_targets monsters stand in the square. splash_at(reach) is the square of that reach round the target: nullopt when vetoed, else
/// the HP left of the others inside. nullopt when no area spell wins.</summary>
/// <tags>magic, area, spell choice, group</tags>
std::optional<group_choice> choose_group_spell(const magic_settings& settings, const game_data& data, const bot_character& character,
	const npc_info& npc, int target_hp_left, const std::function<std::optional<std::vector<int>>(int reach)>& splash_at);

/// <summary>A deliberate mistake (HH-0688): the attack spell next after best by choose_attack_spell's rule, never an area spell (so
/// it never needs the area check, d-159), castable with the MP it has. nullopt when it knows no other.</summary>
/// <tags>magic, spell choice, intelligence, mistakes</tags>
std::optional<spell_choice> weaker_attack_spell(const magic_settings& settings, const game_data& data, const bot_character& character,
	const npc_info& npc, const spell_choice& best);

/// <summary>The mana of the cheapest attack spell it knows and could cast (cast_chance at min_cast_chance); 0 when none.</summary>
int cheapest_attack_mana(const magic_settings& settings, const game_data& data, const bot_character& character);

/// <summary>The known spell of a role it would cast now: the strongest heal (great heal before heal), the defence shield, recall; with
/// cast_chance at min_cast_chance. nullopt when none.</summary>
std::optional<int> known_spell(const magic_settings& settings, const game_data& data, const bot_character& character, spell_role::type role);

/// <summary>What a target is worth to a caster with its mana: 1 when its MP (and mana_potion_mp, what its mana potions would give) covers
/// the casts the kill needs, else (cover)^mana_weight: a target that needs more MP than it has falls down the list.</summary>
/// <tags>magic, target score, mana</tags>
double spell_target_factor(const magic_settings& settings, int mana_needed, int mp, int mana_potion_mp);

/// <summary>Whether to fight by spell now (a caster's mana mode, with hysteresis): it stops when its MP holds fewer than
/// melee_below_casts casts of its cheapest attack spell and it has no mana potion, and starts again from resume_casting_mp_share of its
/// MP (or once it holds a mana potion).</summary>
/// <tags>magic, mana, weapon</tags>
bool casting_mode(const magic_settings& settings, bool casting_now, int mp, int max_mp, int cheapest_mana, int mana_potions);

/// <summary>The slip at a caster's change back to casting (HH-0687, HH-0688): how long it keeps its melee weapon in hand though its MP
/// came back, when wit slips (one roll) melee_linger_seconds for a bright bot up to three times it for a new player, else 0.
/// Intelligence 1 (or a linger of 0) draws nothing.</summary>
/// <tags>magic, weapon, intelligence, mistakes</tags>
bot_time melee_linger(const magic_settings& settings, const wits& wit, std::mt19937& random);

/// <summary>Whether to heal by spell: out of a fight, HP below heal_below_hp_share, and the heal leaves MP for heal_mp_reserve_casts
/// casts of its cheapest attack spell.</summary>
bool wants_heal_spell(const magic_settings& settings, int hp, int max_hp, int mp, int heal_mana, int cheapest_mana);

/// <summary>What a fight asks of a defence shield (HH-0748 step 4).</summary>
struct shield_threat
{
	double damage = 0.0;         // the best hits summed of the monsters that can hit it: the target and those attacking or closing in (max damage over 0)
	int max_hp = 0;              // the caster's maximum HP
	double fight_seconds = 0.0;  // how long the fight is expected to last (the casts left to kill the target times the cast cycle)
	bool one_cast_kill = false;  // the target dies to one more cast
	bool pit_pull = false;       // a pit pull with hitters starts (the pit tactic's hook, HH-0748 step 5: no pits exist before it)
	int unconfirmed = 0;         // its shield casts on this target that no mana fall confirmed (refused, fizzled, cut off): shield_retry_max ends them
	bool habit = false;          // a habit-shield slip (HH-0748 step 8): a pit pull shields even with no hitters (mana and protection rules hold)
};

/// <summary>Whether to cast the defence shield (HH-0748 step 4): a citizen with no protection on (protection
/// is its protect_kind), MP for it plus protect_mp_reserve_casts casts, and either a pit pull with hitters (or with a habit slip) or the monsters' best hits summing
/// to shield_threat_share of its max HP in a fight of at least shield_min_fight_seconds. Never against hitters of 0 damage nor a target that
/// dies to one cast. A shield that lapsed is cast again under the same test.</summary>
bool wants_shield(const magic_settings& settings, bool traveller, int protection, int mp, int shield_mana, int cheapest_mana, const shield_threat& threat);

/// <summary>The heal spell to cast on itself now (known_spell heal and wants_heal_spell at hp); nullopt for none.</summary>
std::optional<int> heal_to_cast(const magic_settings& settings, const game_data& data, const bot_character& character, int hp);

/// <summary>Whether to cast a stamina spell on itself (HH-0718, d-190: a mage with stamina recovery runs on and fills up with the spell):
/// not threatened, SP below stamina_cast_sp_share of its maximum, and the cast leaves at least stamina_cast_mana_floor of the maximum MP
/// for fighting.</summary>
/// <tags>magic, stamina, mana</tags>
bool wants_stamina_cast(const magic_settings& settings, int sp, int max_sp, int mp, int max_mp, int stamina_mana, bool threatened);

/// <summary>The stamina spell to cast on itself now: the strongest it knows (known to castable) that wants_stamina_cast allows; nullopt
/// for none.</summary>
std::optional<int> stamina_to_cast(const magic_settings& settings, const game_data& data, const bot_character& character, bool threatened);

/// <summary>The defence shield to cast on itself in a fight (known_spell shield, the great one before the plain, and wants_shield); nullopt for none.</summary>
std::optional<int> shield_to_cast(const magic_settings& settings, const game_data& data, const bot_character& character, const shield_threat& threat);

/// <summary>The MP its mana potions would give: each one's average effect times its count.</summary>
int mana_in_potions(const game_data& data, const bot_character& character);

/// <summary>Whether a caster at from may cast at target: within its drawn distance and the server's cast range (cast_range.h; the rows
/// down are one short of the rows up).</summary>
bool in_cast_reach(tile_pos from, tile_pos target, int distance);

/// <summary>Whether an area spell at target may go off: the caster outside its reach, and no other tile in others (players and other
/// monsters in view) within reach + clearance of it, so it hits nobody else's monster and no player (d-159).</summary>
bool area_clear(tile_pos target, int reach, int clearance, tile_pos self, const std::vector<tile_pos>& others);

/// <summary>The nearest distance an area spell of this reach is cast from: area_cast_distance_min, and never inside the reach itself.</summary>
int area_cast_distance(const magic_settings& settings, int reach);

/// <summary>How an area cast stands at a distance from its target (the aim of area_cast_distance's rule).</summary>
namespace area_stance
{
enum type
{
	far_enough,   // at or past the area distance: cast at the target
	spared,       // past the reach but short of the area distance: step back if it can, else cast at the target all the same
	inside,       // inside the reach: step back if it can, else aim at an offset tile (area_offset_tile)
};
}

/// <summary>The stance of a caster distance tiles from the target of an area spell of this reach and area distance.</summary>
area_stance::type area_stance_at(int distance, int reach, int area_distance);

/// <summary>Whether the fight will cast the area spell it would choose at this monster, from distance tiles (HH-0766): the estimate of a hunt pick
/// calls it so it prices the spell the fight casts. True when the spell choice with area spells allowed is no area spell (nothing to veto); false
/// when that spell's square (square_at(reach), the fight's scan_area) is vetoed or the caster stands inside its reach (area_stance::inside: the
/// fight steps back within a budget, else casts the single-target spell, and a monster closing in spends the budget).</summary>
/// <tags>magic, area, spell choice, estimate</tags>
bool area_castable_at(const magic_settings& settings, const game_data& data, const bot_character& character, const npc_info& npc, int distance,
	const std::function<area_square(int reach)>& square_at);

/// <summary>Whether no tile in others lies within reach + clearance of aim (the half of area_clear that leaves the caster out).</summary>
bool area_others_clear(tile_pos aim, int reach, int clearance, const std::vector<tile_pos>& others);

/// <summary>Whether an area cast at aim may still go off: the caster outside its reach and no one in others within reach + clearance.</summary>
bool area_aim_safe(tile_pos aim, int reach, int clearance, tile_pos self, const std::vector<tile_pos>& others);

/// <summary>An aim tile for an area spell when the caster stands too close to the target to step back: a tile whose area (reach) still
/// holds target, outside the caster's own reach, inside the server's cast range, with others clear of it. The one farthest from the caster
/// wins, then the nearest to the target; nullopt when none. Cast at it with target id 0 (a ground cast).</summary>
std::optional<tile_pos> area_offset_tile(tile_pos target, int reach, int clearance, tile_pos self, const std::vector<tile_pos>& others);

/// <summary>Whether the character's hands let it cast: the right hand empty or a wand, the left hand and both hands empty
/// (magic_manager.cpp player_magic_gate refuses anything else, after the release has used the precast).</summary>
bool hands_free_for_casting(const game_data& data, const bot_character& character);

/// <summary>The bag slots worn in a place that stops a cast (a weapon that is no wand, a shield, a two-hander); empty when its hands are free.</summary>
std::vector<int> slots_blocking_cast(const game_data& data, const bot_character& character);

/// <summary>Whether an item may be held while casting (HH-0687): a right-hand weapon of the wand class. The server's gate allows that
/// alone in the hands (magic_manager.cpp player_magic_gate; 2.20 Game.cpp PlayerMagicHandler: right-hand appearance 35..38, the wands and
/// staves, and nothing in the left hand or both hands). The shop's magic wands (MS0, MS10, MS20) and the wizard and dark mage staves.</summary>
/// <tags>magic, wand, hands</tags>
bool allows_casting(const item_info& info);

/// <summary>What an item is worth to a caster's hands (HH-0687): 0 for one that stops a cast; else 1 for leave to cast plus its mana
/// save percent (an AttackManaSave weapon's effect value 4, item_manager.cpp: MS20 saves 20%). Its melee damage counts for nothing.</summary>
/// <tags>magic, wand, casting value</tags>
double casting_value(const item_info& info);

/// <summary>The bag slot of the best cast-allowing item it could hold (casting_value, worn or not): durability left, can_wear (level 30
/// for the shop's MS0), not refused; the worn one on a tie. -1 for none. Its wand skill does not matter: a wand is held to cast. With the
/// loot rules, a slot is worth cast_gear_worth (HH-0770: a Special wand's cast chance counts).</summary>
/// <tags>magic, wand, hands</tags>
int best_cast_gear(const game_data& data, const bot_character& character, const std::vector<int>& refused, const loot_settings* rules = nullptr);

/// <summary>What a caster's hands hold (HH-0687).</summary>
enum class hands_kind : std::uint8_t
{
	cast_gear,   // a cast-allowing wand or staff
	empty,       // nothing: it casts bare-handed
	melee,       // a weapon that stops a cast: out of mana in a fight only
};

/// <summary>One step towards a caster's hands: the slot to equip or the slot to release (-1 none), and what the hands hold once done.</summary>
struct hands_step
{
	hands_kind kind = hands_kind::empty;
	int equip = -1;
	int release = -1;
	bool done() const { return equip < 0 && release < 0; }
};

/// <summary>What a caster's hands are set for (HH-0687).</summary>
enum class hands_mode : std::uint8_t
{
	casting,   // it casts (bot_brain::casting): a weapon that stops a cast is put away
	waiting,   // out of casting mode, out of a fight: nothing put away until the MP is back (no swap per fight)
	melee,     // a fight out of casting mode: a weapon comes out
};

/// <summary>The next step to a caster's hands (HH-0687): what a player who plays a mage holds.</summary>
/// <tags>magic, wand, hands, weapon</tags>
/// <remarks>
/// - casting: its best cast gear (best_cast_gear) in hand, the server displacing whatever the right hand or both hands held; else every
///   slot that stops a cast released, one a step (empty hands).
/// - waiting: its best cast gear taken out as in casting; else nothing changes (a weapon in hand stays until it casts again).
/// - melee: cast gear already in hand stays and fights (no swap at all); else its best cast gear; else any weapon already wielded; else
///   the best melee weapon it could wield (usable_weapon_slot); else its fists.
/// </remarks>
hands_step caster_hands(const game_data& data, const bot_character& character, hands_mode mode, const std::vector<int>& refused,
	const loot_settings* rules = nullptr);

/// <summary>A caster as a fighter against one monster (HH-0687): its best attack spell for it (choose_attack_spell with the character's MP)
/// as the planner's swing, the spell's damage over prior_hit_chance (the planner takes that share of swings as hits; a spell's damage
/// carries its own cast and hit chances) once a cast_cycle, and how much of the kill its MP and potion_mp pay for (cover, 0..1).</summary>
struct spell_fight
{
	fighter me;
	double cover = 1.0;        // the share of the kill's mana its MP (and mana potions) pay for
	double mana_factor = 1.0;  // spell_target_factor: the target value's mark-down for that share
};

/// <summary>The spell_fight of a caster against a monster from base (its level, HP and caution); nullopt when no attack spell it knows
/// and has the MP for would land. The one rule for the hunt's target choice and the spot ranking (bot_spots.h).</summary>
/// <tags>magic, planner, spots, target score</tags>
std::optional<spell_fight> spell_fighter(const magic_settings& settings, const game_data& data, const bot_character& character, const npc_info& npc,
	const fighter& base, bot_time cast_cycle, int potion_mp, bool area_ok);

/// <summary>What became of one cast (spell_caster).</summary>
enum class cast_outcome : std::uint8_t
{
	none,          // nothing finished this tick
	released,      // the release went out this tick (a swing for the hunt's kill credit); landed or unpaid follows
	landed,        // released and paid: the MP fell (a hit or a resisted spell; the spell went off)
	fizzled,       // released and failed its roll: the server's magic_failed event on the caster (the cast chance at work, no MP)
	unpaid,        // released, no MP fell and no fizzle within the answer time: refused (report candidate)
	interrupted,   // a hit cut the cast off (SpellInterrupted): no release was sent
	refused,       // the precast was refused (a motion reject) or never answered
	abandoned,     // given up before the release (the target gone, the bot moved)
};

/// <summary>An outcome's name for the logs.</summary>
std::string_view cast_outcome_name(cast_outcome outcome);

/// <summary>One cast at a time on the session (HH-0668): precast, the cast's frames, the release, the answer.</summary>
/// <tags>magic, cast, precast, timing</tags>
/// <remarks>
/// - begin: the precast (navigator::precast, CommandMotion Magic) when the hands are free and the motion channel is ready.
/// - Its MotionConfirm opens the release. The release goes no sooner than the cast's frames (action_timing.h) plus release jitter
///   after the precast, and release_gap after the last release or swing (the server's 1000 ms, player_magic_gate), from the precast's
///   tile, with the same spell and the target's object id (the server snaps the aim to it, magic_manager.cpp player_magic_aim).
/// - A hit while casting (SpellInterrupted) makes the server refuse the release: none is sent; the outcome is interrupted. The bot
///   must not move between the precast and the release: the owner holds still while holding() (any step uses the precast up).
/// - The answer: the MP falls (landed), a magic_failed event on itself (fizzled), else after cast_answer_ms unpaid (refused).
/// </remarks>
class spell_caster
{
public:
	/// <summary>Starts a cast at target (its object id, 0 for a tile) when nothing is cast now, the hands are free and the motion channel
	/// is ready; false otherwise (nothing sent).</summary>
	bool begin(bot_session& session, const game_data& data, int magic_id, tile_pos target, std::uint16_t target_id, bot_time now);
	/// <summary>Moves the aim to where the target stands now (it may walk during the cast).</summary>
	void aim(tile_pos target) { m_target = target; }
	/// <summary>Holds the cast out (HH-0748 step 5, the pit): no release before until_ms, however ready. The server keeps a precast with no
	/// time limit (action_state.h take_precast), so a hold costs nothing but a hit, which cuts it off. Every new cast starts unheld, and the
	/// hold lapses at until_ms, so a hold nobody lifts never freezes the caster.</summary>
	void hold_until(bot_time until_ms) { m_hold_until_ms = until_ms; }
	/// <summary>Lifts the hold: the release goes as soon as the frames, the jitter and the gap allow.</summary>
	void release_hold() { m_hold_until_ms.reset(); }
	/// <summary>Drives the cast; returns what finished this tick.</summary>
	cast_outcome update(bot_session& session, const magic_settings& settings, std::mt19937& random, bot_time now);
	/// <summary>Gives the cast up before its release (the target died or went): the precast is used; abandoned when one was out. A cast
	/// already released runs on to its answer (update).</summary>
	cast_outcome abandon(bot_session& session);
	/// <summary>Ends the cast without touching the navigator's precast (HH-0718): for an owner that lost its claim on the navigator, whose
	/// precast may now be another caster's. A release already sent is left to run to its answer.</summary>
	void forget()
	{
		if (!holding()) return;
		m_phase = phase::idle;
		m_hold_until_ms.reset();
	}
	/// <summary>Whether a cast is out: the bot must not move nor swing (holding) until it ends.</summary>
	bool active() const { return m_phase != phase::idle; }
	/// <summary>Whether the bot must stand still: a precast is out or open.</summary>
	bool holding() const { return m_phase == phase::precasting || m_phase == phase::ready; }
	int magic_id() const { return m_magic_id; }
	/// <summary>The tile the cast is aimed at (the precast's, or the last aim()).</summary>
	tile_pos aim_tile() const { return m_target; }

	/// <summary>Frees the hands for casting (HH-0668): releases one blocking slot a time and waits for ItemReleased; an item the server
	/// did not answer for within hands_answer_ms was not worn there (a silent equip refusal) and is unmarked. True when the hands are free.</summary>
	bool free_hands(bot_session& session, const magic_settings& settings, const game_data& data, bot_time now);

private:
	enum class phase : std::uint8_t
	{
		idle,
		precasting,   // the precast is out
		ready,        // accepted: waiting for the frames, the jitter and the gap
		released,     // the release is out: waiting for the MP to fall
	};

	cast_outcome finish(cast_outcome outcome);
	/// <summary>Drops the session's held precast, then finishes with the outcome.</summary>
	cast_outcome drop_precast(bot_session& session, cast_outcome outcome);
	/// <summary>The precast is out: ready on its MotionConfirm, refused on a timeout or a rejection, interrupted on SpellInterrupted.</summary>
	cast_outcome update_precasting(bot_session& session, const magic_settings& settings, std::mt19937& random, bot_time now);
	/// <summary>Holding the precast: releases once the frames, the jitter and the gap are spent; abandons if the hold was lost or moved.</summary>
	cast_outcome update_ready(bot_session& session, const magic_settings& settings, bot_time now);
	/// <summary>The release is out: landed on an MP fall, fizzled on a magic_failed entry, unpaid when neither comes.</summary>
	cast_outcome update_released(bot_session& session, const magic_settings& settings, bot_time now);

	phase m_phase = phase::idle;
	int m_magic_id = -1;
	tile_pos m_target;
	std::uint16_t m_target_id = 0;
	bot_time m_sent_ms = 0;          // the precast, then the release
	bot_time m_release_at_ms = 0;    // the earliest release (the frames and the jitter; the gap is checked as it goes)
	std::optional<bot_time> m_hold_until_ms;   // hold_until: no release before then
	int m_interrupts_before = 0;
	int m_mp_falls_before = 0;
	int m_fizzles_before = 0;
	int m_release_slot = -1;         // a slot released for free hands, waiting for ItemReleased
	bot_time m_release_sent_ms = 0;
};

/// <summary>Why a cast that cost mana did nothing, or that it did something (HH-0763 item B). The server resolves a damage spell on the
/// tile it is aimed at when the cast is processed (magic_manager.cpp player_magic_damage_spot) and pays the mana whatever it finds there;
/// it has no line-of-sight test, so there is no obstacle cause.</summary>
/// <tags>magic, cast trace</tags>
namespace cast_cause
{
	enum type : std::uint8_t
	{
		landed,           // damage (or a death) seen on the target or in the area after the release
		shared,           // as landed, but a player also fought the target in the window: not clearly this cast's
		fizzled,          // the cast failed its roll (magic_failed): no effect by design, counted, not fed one by one
		refused,          // no MP fall and no fizzle within the answer time
		already_dead,     // the target was dead (a death seen) when the cast was released
		out_of_range,     // the aim was past the cast range from the caster's tile (the server does not refuse such a cast; it may clamp the aim)
		target_moved,     // the target was seen off the tile it stood on at the release, soon after it
		absorbed,         // damage entries were seen on the target but carried no damage (immune, absorbed)
		mana_no_damage,   // mana spent, nothing else seen: resisted, or a silent server exit (HP at or below 0, an immune monster type)
		count
	};
}

/// <summary>Whether a release is an attack cast the trace follows: the fight's cast at its target, or the pit's held area cast, never a
/// shield. The hunt reads it before note_pit_cast, which clears the pit's area_cast on the release.</summary>
inline bool traces_attack_cast(bool shield_pending, bool at_target, bool pit_area_cast)
{
	return !shield_pending && (at_target || pit_area_cast);
}

/// <summary>A cause's name for the feed and the summary.</summary>
std::string_view cast_cause_name(cast_cause::type cause);

/// <summary>What was seen of one cast, as classify_cast reads it.</summary>
/// <tags>magic, cast trace</tags>
struct cast_observation
{
	bool paid = false;               // the MP fell
	bool fizzled = false;            // a magic_failed event
	bool damage_seen = false;        // damage on the target or an NPC in the area
	bool hit_no_damage = false;      // damage entries seen, none carrying damage
	bool killed = false;             // a death of the target or an NPC in the area at or after the release
	bool shared = false;             // a player fought the target in the window
	bool target_dead_before = false; // the target's death was seen before the release
	bool out_of_range = false;       // the aim past the cast range (the server does not refuse it; it may clamp the aim)
	bool target_moved = false;       // the target seen off its tile (or gone from view) soon after the release
};

/// <summary>The cause of a cast from what was seen: an effect first (landed, or shared when a player fought the target too), then the
/// reasons it had none, the most specific first (a fizzle, a dead target, a range, no payment, hits without damage, a moved target), else
/// mana spent with nothing to show.</summary>
/// <tags>magic, cast trace, classifier</tags>
cast_cause::type classify_cast(const cast_observation& seen);

/// <summary>An NPC a cast could hit, as it stood at the release (the baselines its later counters are read against).</summary>
struct cast_watch
{
	std::uint16_t id = 0;
	std::uint32_t life = 0;   // seen_entity::life: a reused id is another monster
	int hits = 0;             // seen_entity::hits_taken at the release
	int damage = 0;           // seen_entity::damage_taken at the release
};

/// <summary>Everything noted of an attack cast when its release goes out.</summary>
/// <tags>magic, cast trace</tags>
struct cast_snapshot
{
	static constexpr std::size_t max_watched = 8;
	int magic_id = -1;
	std::uint16_t target_id = 0;           // 0 for a ground cast (an area spell aimed at a tile)
	bool has_target = false;               // the cast is aimed at a monster the hunt picked (not a pit's ground cast)
	bool target_watched = false;           // watch[0] is that monster; false when it was already out of view at the release
	int config_id = -1;
	tile_pos from;                         // the caster's tile
	tile_pos aim;                          // where the cast was aimed
	tile_pos target_tile;                  // where the target stood
	int distance = 0;                      // from the caster to the aim, in tiles
	int in_area = 0;                       // NPCs watched in an area spell's square
	int mp_before = 0;
	double hit_chance = 0.0;               // cast chance x the spell's hit chance on this monster (0 when unknown)
	int hp_max = 0;                        // the monster's top HP (0 when unknown)
	int damage_before = 0;                 // the damage seen on the target before the release
	bool target_dead_before = false;
	bool out_of_range = false;
	std::array<cast_watch, max_watched> watch{};   // the target first, then the NPCs in the square
	std::uint8_t watched = 0;
};

/// <summary>One followed cast, and once finished its cause.</summary>
/// <tags>magic, cast trace</tags>
struct traced_cast
{
	cast_snapshot shot;
	bot_time sent_ms = 0;
	cast_outcome answer = cast_outcome::released;   // released until the MP fell (landed), a fizzle or the answer time ran out (unpaid)
	int mp_after = 0;
	std::uint64_t owner = 0;         // the hunt task that released it (cast_tracker::new_owner): another task never finishes its unanswered casts
	bool open = true;                // still collecting damage; the next release or the window closes it
	int damage = 0;                  // damage seen on the watched NPCs
	int hits = 0;                    // damage entries seen on them
	bool killed = false;
	bool shared = false;
	bool moved = false;
	tile_pos moved_to;
	bool gone = false;               // the target left view without a death
	bot_time moved_after_ms = 0;
	cast_cause::type cause = cast_cause::mana_no_damage;
};

/// <summary>The last casts of a bot, summed.</summary>
struct cast_summary
{
	int casts = 0;
	std::array<int, cast_cause::count> by_cause{};
	double hit_chance_sum = 0.0;
};

/// <summary>Follows each attack cast of one bot from its release: after the window (or the next release) it knows whether the spell hit
/// something, and if not, why. A fixed number of casts at once, no allocation after construction, resolved from the world view alone.</summary>
/// <tags>magic, cast trace</tags>
/// <remarks>Damage entries carry no attacker, so damage on the target after a release is credited to the cast; a release closes the
/// previous cast, so two casts never share a hit, and a player fighting the target in the window marks a cast shared.</remarks>
class cast_tracker
{
public:
	cast_tracker() { m_finished.reserve(8); }
	/// <summary>A token for a task to release casts under; another task's update drops the casts still waiting for an answer.</summary>
	std::uint64_t new_owner() { return ++m_owners; }
	/// <summary>A release went out: the casts still open are sampled and closed, and this one is followed. At capacity a stale oldest
	/// cast is dropped, else finished as it stands.</summary>
	void note_release(const world_view& view, const cast_snapshot& shot, const magic_settings& settings, bot_time now, std::uint64_t owner = 0);
	/// <summary>The caster's answer to the newest release: landed, fizzled or unpaid; mp is the bot's MP now.</summary>
	void note_answer(cast_outcome answer, int mp);
	/// <summary>Samples the open casts and finishes the ones that are over; they wait in finished() until clear_finished().</summary>
	void update(const world_view& view, const magic_settings& settings, bot_time now, std::uint64_t owner = 0);
	const std::vector<traced_cast>& finished() const { return m_finished; }
	void clear_finished() { m_finished.clear(); }
	/// <summary>The sums of the casts finished since the last one taken, once at least every of them; nullopt before that.</summary>
	std::optional<cast_summary> take_summary(int every);
	/// <summary>Casts followed now.</summary>
	std::size_t tracked() const { return m_count; }

private:
	void sample(const world_view& view, traced_cast& cast, const magic_settings& settings, bot_time now) const;
	void finish(traced_cast& cast);

	std::array<traced_cast, 8> m_casts;
	std::size_t m_count = 0;
	std::uint64_t m_owners = 0;
	std::vector<traced_cast> m_finished;
	cast_summary m_summary;
};

/// <summary>The feed line of a cast that had no effect: the spell, the target, the cause and what was seen.</summary>
std::string cast_report_line(const traced_cast& cast, std::string_view spell, std::string_view monster, const magic_settings& settings);

/// <summary>The summary line: casts, landed against no effect by cause, the hit chance expected and the share of paid casts that landed.</summary>
std::string cast_summary_line(const cast_summary& summary);

} // namespace hb::bot_host
