#pragma once
#include <cstdint>

class CGame;

class RegenManager
{
public:
	RegenManager() = default;
	~RegenManager() = default;

	void set_game(CGame* game) { m_game = game; }

	/// <summary>Runs once per client per game tick from the main loop: hunger consumption, regen slowdown, HP/MP/SP regen and poison.</summary>
	/// <tags>hunger, poison</tags>
	void process_client_tick(int client_h, uint32_t time);

private:
	CGame* m_game = nullptr;

	/// <summary>Returns true when the client is in a state that blocks all passive regen: dead, not initialized, hunger depleted or meditating.</summary>
	/// <tags>hunger, meditation</tags>
	bool is_regen_suppressed(int client_h) const;

	void tick_hunger(int client_h, uint32_t time);
	void tick_hp(int client_h, uint32_t time, int hunger_delay_ms);
	void tick_mp(int client_h, uint32_t time, int hunger_delay_ms);
	void tick_sp(int client_h, uint32_t time, int hunger_delay_ms);
	void tick_poison(int client_h, uint32_t time);

	/// <summary>Rolls one HP regen amount: the low, high or average (picked at random, one in three each) of three rolls floored at the formula minimum, plus variance, side-effect penalty, stored HP and the percent bonus.</summary>
	/// <tags>hp, dice</tags>
	int calc_hp_regen(int client_h) const;

	/// <summary>Rolls one MP regen amount the same way as HP, from magic and angelic magic, with the percent bonus.</summary>
	/// <tags>mp, dice</tags>
	int calc_mp_regen(int client_h) const;

	/// <summary>Rolls one SP regen amount the same way as HP, from vitality, with the percent bonus.</summary>
	/// <tags>sp, dice</tags>
	int calc_sp_regen(int client_h) const;

	/// <summary>Returns the milliseconds to add to regen intervals for hunger: (30 - hunger) * 1000 at 30 or below, else 0.</summary>
	/// <tags>hunger</tags>
	int calc_hunger_delay(int hunger_status) const;

	/// <summary>Applies a percentage bonus: base + (base * percent / 100), truncated to int.</summary>
	static int apply_percent_bonus(int base, int percent);
};
