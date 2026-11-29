#include "intent_resolver.h"

#include "owner_type.h"

namespace hb::client::action
{

namespace
{
	bool within(const attack_input& in, int tiles)
	{
		return in.dist_x <= tiles && in.dist_y <= tiles;
	}

	/// <summary>Big mobs and the gate can be struck from 2 tiles with any weapon.</summary>
	/// <tags>attack reach, wyvern, gate</tags>
	bool is_large_target(short owner_type)
	{
		namespace owner = hb::shared::owner;
		return owner_type == owner::Wyvern || owner_type == owner::FireWyvern || owner_type == owner::Abaddon
			|| owner_type == owner::Gate;
	}

	/// <summary>True when the player can swing at the target from where it stands.</summary>
	/// <tags>attack reach, weapon skill, super attack</tags>
	bool in_reach(const attack_input& in)
	{
		if (within(in, 1))
		{
			return true;
		}
		if (within(in, 2) && is_large_target(in.target_type))
		{
			return true;
		}
		switch (in.weapon_skill)
		{
		case weapon_skill::bow:
			return true;
		case weapon_skill::long_sword:
			return (within(in, 3) && in.can_super_attack && in.attack_type != attack_style::storm_blade_crit)
				|| (within(in, 5) && in.can_super_attack && in.attack_type == attack_style::storm_blade_crit)
				|| (within(in, 3) && in.attack_type == attack_style::storm_blade);
		case weapon_skill::fencing:
			return within(in, 4) && in.can_super_attack;
		case weapon_skill::axe:
		case weapon_skill::hammer:
		case weapon_skill::wand:
			return within(in, 2) && in.can_super_attack;
		default:
			return false;
		}
	}

	/// <summary>Weapons whose wielder walks toward a target out of reach; any other weapon ignores the click.</summary>
	/// <tags>attack approach, weapon skill</tags>
	bool closes_in(int skill)
	{
		switch (skill)
		{
		case weapon_skill::open_hand:
		case weapon_skill::short_sword:
		case weapon_skill::long_sword:
		case weapon_skill::fencing:
		case weapon_skill::axe:
		case weapon_skill::hammer:
		case weapon_skill::wand:
			return true;
		default:
			return false;
		}
	}

	/// <summary>True when the target is exactly 2 tiles away, straight up, down or sideways, or diagonally: the range a dash starts from.</summary>
	/// <tags>dash, attack move, storm blade</tags>
	bool at_dash_distance(const attack_input& in)
	{
		const bool diagonal = in.dist_x == 2 && in.dist_y == 2;
		const bool vertical = in.dist_x == 0 && in.dist_y == 2;
		const bool horizontal = in.dist_x == 2 && in.dist_y == 0;
		if (in.weapon_skill == weapon_skill::long_sword)
		{
			// As in 3.82 (operator precedence): the StormBlade cannot dash horizontally, but can on the other two.
			return diagonal || vertical || (horizontal && in.attack_type != attack_style::storm_blade);
		}
		return diagonal || vertical || horizontal;
	}
}

intent resolve_walk(bool wants_run, bool has_stamina, bool is_human)
{
	const bool run = wants_run && has_stamina && is_human;
	return { run ? intent_kind::run : intent_kind::move, 0, true };
}

intent resolve_attack(const attack_input& in)
{
	if (in_reach(in))
	{
		return { intent_kind::attack, in.attack_type, false };
	}
	if (in.kind == click_kind::right || !closes_in(in.weapon_skill))
	{
		return {};
	}
	if (in.kind == click_kind::ctrl_left && at_dash_distance(in))
	{
		if (!(in.wants_run && in.has_stamina))
		{
			return { intent_kind::move, 0, true };
		}
		if (in.weapon_mastered)
		{
			return { intent_kind::attack_move, in.attack_type, false };
		}
		// As in 3.82, the dash approach runs without the human check resolve_walk makes.
		return { intent_kind::run, 0, true };
	}
	return resolve_walk(in.wants_run, in.has_stamina, in.is_human);
}

} // namespace hb::client::action
