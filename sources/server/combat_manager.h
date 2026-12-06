#pragma once

#include <cstdint>
#include "entity_relationship.h"
#include "direction_helpers.h"
using hb::shared::direction::direction;

class CGame;
class CClient;

class CombatManager
{
public:
	CombatManager() = default;
	~CombatManager() = default;

	void set_game(CGame* game) { m_game = game; }

	uint32_t calculate_attack_effect(short target_h, char target_type, short attacker_h, char attacker_type, int tdX, int tdY, int attack_mode, bool near_attack = false, bool is_dash = false, bool arrow_use = false);
	bool calculate_durability_decrement(short target_h, short attacker_h, char attacker_type, char target_type, int armor_type);

	void effect_damage_spot(short attacker_h, char attacker_type, short target_h, char target_type, short v1, short v2, short v3, bool exp, int attr = 0);
	void effect_damage_spot_damage_move(short attacker_h, char attacker_type, short target_h, char target_type, short atk_x, short atk_y, short v1, short v2, short v3, bool exp, int attr);
	void effect_hp_up_spot(short attacker_h, char attacker_type, short target_h, char target_type, short v1, short v2, short v3);
	void effect_sp_up_spot(short attacker_h, char attacker_type, short target_h, char target_type, short v1, short v2, short v3);
	void effect_sp_down_spot(short attacker_h, char attacker_type, short target_h, char target_type, short v1, short v2, short v3);

	/// <summary>Rolls whether the target resists a magic hit.</summary>
	/// <tags>magic resistance, hero armor, slate</tags>
	/// <returns>True when the target resists.</returns>
	/// <remarks>The invincible slate always resists; a hit ratio of 10000 or more has 10000 deducted; mage hero armor (bonus 2) adds 50 to the resistance roll.</remarks>
	bool check_resisting_magic_success(direction attacker_dir, short target_h, char target_type, int hit_ratio);
	/// <summary>Rolls whether the target resists an ice hit.</summary>
	/// <tags>ice, freeze, magic resistance</tags>
	/// <remarks>The attacker's ice attack ratio widens the die, so a higher ratio makes the resist roll less likely to succeed. Admins are immune to freezing (3.82). attacker_dir is unused, as in 3.82 (bCheckResistingIceSuccess, Game.cpp:33030).</remarks>
	bool check_resisting_ice_success(direction attacker_dir, short target_h, char target_type, int hit_ratio);
	bool check_resisting_poison_success(short owner_h, char owner_type);

	void client_killed_handler(int client_h, int attacker_h, char attacker_type, short damage);

	void poison_effect(int client_h, int v1);
	/// <summary>The chance in percent that a poison tick ends the player's poison.</summary>
	[[nodiscard]] int poison_cure_chance(const CClient& client) const;
	void check_fire_bluring(char map_index, int sX, int sY);
	void armor_life_decrement(int attacker_h, int target_h, char owner_type, int value);

	void check_attack_type(int client_h, short * spType);
	/// <summary>Returns true when the player can land a swing of this attack type from its tile on (dX, dY), which the given owner occupies.</summary>
	/// <tags>swing, reach, attack type</tags>
	/// <remarks>Melee only: a bow shot is limited by in_shot_range. The reach is the one the client swings from (game/action/attack_reach.h), for every type; a plain swing with the StormBringer, such as the forced dash swing, has the plain reach. check_attack_type has already turned a type 5 without the StormBringer into a plain swing.</remarks>
	bool in_swing_reach(int client_h, short type, short dX, short dY, short owner, char owner_type) const;
	/// <summary>Returns true when the player can shoot a bow at the tile (x, y): the cast range it shares with spells (game/action/cast_range.h).</summary>
	/// <tags>bow, shot range, directional bow, cast range</tags>
	/// <remarks>The client tests the same range from the same tile when it shoots (intent_resolver.cpp in_reach), so an honest shot is never refused: a shot is sent in the frame that tested it, and one sent from another tile than the server's is rejected before this test.</remarks>
	bool in_shot_range(int client_h, int x, int y) const;
	/// <summary>Ends the player's invisibility when its swing is made at a live player or NPC the rules let it attack (d-112).</summary>
	/// <tags>invisibility, swing, reveal</tags>
	/// <remarks>Whether the swing hits does not matter. In peace mode, or at a tile with nothing live on it, the player stays hidden.</remarks>
	void reveal_swinger(int client_h, short owner, char owner_type);
	int  get_weapon_skill_type(int client_h);
	int  get_combo_attack_bonus(int skill, int combo_count);

	bool analyze_criminal_action(int client_h, short dX, short dY, bool is_check = false);
	bool get_is_player_hostile(int client_h, int owner_h);
	/// <summary>Whether a player attacker may not harm this innocent player because they share a side and the target stands in its own town (2.20 DEF_SAMESIDETOWNPROTECT, USA build, d-170). Travellers count as one side, as in 2.20.</summary>
	/// <tags>same side, town, protection, pvp</tags>
	bool is_same_side_town_protected(int target_h, char attacker_type, char attacker_side) const;
	int  get_player_relationship_raw(int client_h, int opponent_h);
	EntityRelationship get_player_relationship(int owner_h, int viewer_h);

	void remove_from_target(short target_h, char target_type, int code = 0);
	int  get_danger_value(int npc_h, short dX, short dY);

	bool pk_log(int action, int attacker_h, int victum_h, char * npc);

private:
	/// <summary>The state shared by the attack_* stages of calculate_attack_effect.</summary>
	/// <tags>attack stages, damage</tags>
	/// <remarks>HH-0135. The stages run in this order: attacker, target, hit chance, base damage, hit roll, landed bonuses, strike (player or NPC: modifiers, the HP funnel, the outcome), weapon wear. A bool stage returns false where the 3.82 function returned 0. The reactions that follow the HP change or a miss are listeners (action/reactions.cpp).</remarks>
	struct attack_context;
	/// <summary>Returns true when the map, the civilian rule and war mode let the player attack a target of this kind.</summary>
	bool swing_admitted(int client_h, char target_type) const;
	/// <summary>Returns true when the owner is a player or NPC that is still alive.</summary>
	bool is_live_target(short owner, char owner_type) const;
	bool attack_attacker(attack_context& c);
	bool attack_target(attack_context& c);
	bool attack_hit_chance(attack_context& c);
	void attack_base_damage(attack_context& c);
	bool attack_landed_bonuses(attack_context& c);
	void attack_strike_player(attack_context& c);
	void attack_absorb_player(attack_context& c);
	void attack_attacker_ability(attack_context& c);
	void attack_target_ability(attack_context& c);
	void attack_wear_armor(attack_context& c);
	void attack_strip_protect_player(attack_context& c);
	void attack_poison_player(attack_context& c);
	void attack_outcome_player(attack_context& c);
	void attack_flinch_player(attack_context& c);
	void attack_release_hold_player(attack_context& c);
	void attack_charge_super_player(attack_context& c);
	bool attack_strike_npc(attack_context& c);
	bool attack_admit_npc(attack_context& c);
	void attack_damage_npc(attack_context& c);
	void attack_strip_protect_npc(attack_context& c);
	bool attack_outcome_npc(attack_context& c);
	bool attack_flinch_npc(attack_context& c);
	void attack_release_hold_npc(attack_context& c);
	void attack_remaining_exp_npc(attack_context& c);
	void attack_wear_weapon(attack_context& c);

	CGame* m_game = nullptr;
};
