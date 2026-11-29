#pragma once

#include <cstdint>

class CPlayer;
class CGame;

class combat_system
{
public:
	static combat_system& get();

	void set_player(CPlayer& player);
	void set_game(CGame& game);

	/// <summary>Returns the attack motion id for the equipped weapon: the weapon's super attack when one is armed and
	/// the weapon skill is 100 or more, else its normal attack.</summary>
	/// <tags>attack motion, super attack, weapon</tags>
	int get_attack_type() const;

	/// <summary>Returns the skill id that governs the equipped weapon (5 open hand, 6 bow, 7 short sword, 8 long
	/// sword, 9 fencing, 10 axe, 14 hammer, 21 wand).</summary>
	/// <tags>weapon skill, skill mastery</tags>
	int get_weapon_skill_type() const;

	/// <summary>True when super attack charges remain, the mode is on and the weapon skill is at 100 or more.</summary>
	/// <tags>super attack, weapon skill</tags>
	bool can_super_attack() const;

private:
	combat_system() = default;

	/// <summary>Returns the weapon_class of the equipped weapon; weapon_class::none (0) when unarmed or the item
	/// config is unavailable.</summary>
	/// <tags>weapon class</tags>
	int8_t get_weapon_class() const;
	CPlayer* m_player = nullptr;
	CGame* m_game = nullptr;
};
