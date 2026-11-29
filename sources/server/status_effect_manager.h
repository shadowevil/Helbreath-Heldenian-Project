#pragma once
#include <cstdint>

class CGame;

class StatusEffectManager
{
public:
	StatusEffectManager() = default;
	~StatusEffectManager() = default;
	void set_game(CGame* game) { m_game = game; }

	void set_hero_flag(short owner_h, char owner_type, bool status);
	void set_berserk_flag(short owner_h, char owner_type, bool status);
	void set_poison_flag(short owner_h, char owner_type, bool status);
	void set_defense_shield_flag(short owner_h, char owner_type, bool status);
	void set_magic_protection_flag(short owner_h, char owner_type, bool status);
	void set_protection_from_arrow_flag(short owner_h, char owner_type, bool status);
	void set_illusion_movement_flag(short owner_h, char owner_type, bool status);
	void set_illusion_flag(short owner_h, char owner_type, bool status);
	void set_ice_flag(short owner_h, char owner_type, bool status);
	void set_invisibility_flag(short owner_h, char owner_type, bool status);
	void set_inhibition_casting_flag(short owner_h, char owner_type, bool status);
	/// <summary>Sets which angel a player carries (1 STR, 2 DEX, 3 INT, 4 MAG; 0 or anything else removes all) and, when temp is above 4, the angelic star percent; then sends the change to nearby clients.</summary>
	/// <tags>angel, buff</tags>
	void set_angel_flag(short owner_h, char owner_type, int status, int temp);

	/// <summary>Rewards harvesting a crop NPC: experience scaled by the crop type, and the crop item dropped at the attacker's tile (type false) or the crop's tile (type true).</summary>
	/// <tags>farming, crop, harvest</tags>
	void check_farming_action(short attacker_h, short target_h, bool type);

private:
	CGame* m_game = nullptr;
};
