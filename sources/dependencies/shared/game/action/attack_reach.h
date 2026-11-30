// attack_reach.h: the attack types a swing names, and how far each one reaches.
//
// The client starts a swing from this reach and the server lands it to the same reach (d-102): both use the value as it
// is, for every type. Change a reach here and both sides move.

#pragma once

#include <algorithm>
#include "owner_type.h"

namespace hb::shared::action
{

/// <summary>The attack types of an Attack request (client combat_system::get_attack_type, server CombatManager::check_attack_type).</summary>
/// <tags>attack type, critical, storm blade, bow</tags>
namespace attack_type
{
	enum type : int
	{
		no_effect = 0,             // the swing plays and does nothing: a bow with no arrows, or a refused swing
		plain = 1,
		bow = 2,
		storm_blade = 5,           // the storm blade's normal swing
		open_hand_critical = 20,
		short_sword_critical = 21,
		fencing_critical = 22,
		long_sword_critical = 23,
		axe_critical = 24,
		bow_critical = 25,
		hammer_critical = 26,
		wand_critical = 27,
		storm_blade_critical = 30,
	};
}

/// <summary>The tiles, on either axis, a melee attack type reaches.</summary>
/// <tags>attack reach, melee, critical</tags>
/// <remarks>Bow shots have no melee reach: each side tests is_bow_shot first.</remarks>
constexpr int attack_reach(int type)
{
	switch (type)
	{
	case attack_type::storm_blade_critical:
		return 5;
	case attack_type::fencing_critical:
		return 4;
	case attack_type::long_sword_critical:
	case attack_type::storm_blade:
		return 3;
	case attack_type::axe_critical:
	case attack_type::hammer_critical:
	case attack_type::wand_critical:
		return 2;
	default:
		return 1;
	}
}

constexpr bool is_bow_shot(int type)
{
	return type == attack_type::bow || type == attack_type::bow_critical;
}

/// <summary>Big mobs and the gate can be struck from 2 tiles with any weapon.</summary>
/// <tags>attack reach, wyvern, gate</tags>
constexpr bool is_large_target(short owner_type)
{
	namespace owner = hb::shared::owner;
	return owner_type == owner::Wyvern || owner_type == owner::FireWyvern || owner_type == owner::Abaddon
		|| owner_type == owner::Gate;
}

/// <summary>A reach against a target of this owner type: at least 2 tiles for a large one.</summary>
/// <tags>attack reach, wyvern, gate</tags>
constexpr int reach_against(int reach, short owner_type)
{
	constexpr int large_target_reach = 2;
	return is_large_target(owner_type) ? (std::max)(reach, large_target_reach) : reach;
}

} // namespace hb::shared::action
