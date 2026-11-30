// intent_resolver.h: one place that turns a click on a target into what the player does (HH-0133, P2 of the
// action-system overhaul).
//
// The reach and approach rules of the four click sites (Ctrl + left click, left click on a hostile, Ctrl + right
// click, right click on a hostile) are pure functions of the click (resolve_walk, resolve_attack); each site's
// differences are named by click_kind. walk_to and attack_target read the game, resolve the click and set the
// command. Which targets a site may attack (hostility, invisibility, NPC talk) stays with the site
// (player_controller.cpp).

#pragma once

#include <cstdint>

class CGame;

namespace hb::client::action
{

// Weapon skill ids (combat_system::get_weapon_skill_type). game.cpp used owner-type constants that share these
// values (Slime 10, OrcMage 14, Guard 21) for the last three.
namespace weapon_skill
{
	enum type : int
	{
		open_hand = 5,
		bow = 6,
		short_sword = 7,
		long_sword = 8,
		fencing = 9,
		axe = 10,
		hammer = 14,
		wand = 21,
	};
}

// combat_system::get_attack_type values the long sword rules test.
namespace attack_style
{
	constexpr int storm_blade = 5;       // normal hit with the StormBlade
	constexpr int storm_blade_crit = 30; // critical hit with the StormBlade
}

namespace click_kind
{
	enum type : uint8_t
	{
		ctrl_left, // Ctrl + left click: out of reach the player closes in, and dashes (AttackMove) from 2 tiles
		left,      // left click on a hostile: out of reach the player closes in, never dashes
		right,     // right click, with or without Ctrl: attacks only in reach, never moves
	};
}

struct attack_input
{
	click_kind::type kind = click_kind::left;
	int dist_x = 0;              // tiles from the player to the target, absolute
	int dist_y = 0;
	short target_type = 0;       // owner type under the cursor
	int weapon_skill = 0;        // weapon_skill::type
	int attack_type = 0;         // combat_system::get_attack_type()
	bool can_super_attack = false;
	bool weapon_mastered = false; // mastery of weapon_skill is 100
	bool wants_run = false;      // Shift held or running mode on
	bool has_stamina = false;    // sp > 0
	bool is_human = false;       // player type 1..6
};

namespace intent_kind
{
	enum type : uint8_t
	{
		none,        // the click does not change the command
		attack,
		attack_move, // the dash: step toward the target and swing
		move,
		run,
	};
}

struct intent
{
	intent_kind::type kind = intent_kind::none;
	int attack_type = 0;    // attack and attack_move: the action type to send
	bool plan_turn = false; // move and run: choose the obstacle turn toward the destination (calculate_player_turn)
};

/// <summary>Walking toward a tile: Run when asked for, with stamina, as a human; Move otherwise.</summary>
/// <tags>walk, run, stamina</tags>
intent resolve_walk(bool wants_run, bool has_stamina, bool is_human);

/// <summary>A click on a target: attack it in reach, else close in as the click kind allows.</summary>
/// <tags>attack, click, dash</tags>
intent resolve_attack(const attack_input& in);

/// <summary>Walks toward (dest_x, dest_y), running when asked for.</summary>
/// <tags>walk, run, intent, click</tags>
void walk_to(CGame& game, short dest_x, short dest_y, uint16_t& action_type);

/// <summary>Attacks the target under the cursor (m_mcx, m_mcy), or closes in on it as the click kind allows.</summary>
/// <tags>attack, click, intent, combat</tags>
void attack_target(CGame& game, click_kind::type kind, short target_type, uint16_t& action_type);

} // namespace hb::client::action
